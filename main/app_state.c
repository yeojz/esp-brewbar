#include "app_state.h"

#include <math.h>
#include <time.h>

#include "devices.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "protocol.h"
#include "rtc.h"

static const char *TAG = "app";

static SemaphoreHandle_t s_lock;
static brew_t s_brew;
static app_config_t s_cfg;
static link_state_t s_link[DEV_COUNT];
static int64_t s_seen_ms[DEV_COUNT];
static int s_rssi[DEV_COUNT];
static bool s_discovering;
static bool s_standby;

static history_t s_history;
static shot_recorder_t s_recorder;
static shot_state_t s_seen_shot;
static uint32_t s_seen_shot_id;
static uint32_t s_open_record_shot_id; /* brew shot id the newest record belongs to, 0 when closed */
static bool s_history_dirty;
static int64_t s_history_changed_ms;
static SemaphoreHandle_t s_history_save_lock;

#define DISCOVERY_MS 15000
/* A dose being adjusted changes the newest shot many times a second; flash is written once it settles. */
#define HISTORY_SETTLE_MS 2000

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void lock(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(s_lock);
}

static void save_config(void)
{
    lock();
    app_config_t snapshot = s_cfg;
    unlock();
    esp_err_t err = settings_save(&snapshot);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving settings failed: %s", esp_err_to_name(err));
    }
}

static void on_link_state(device_id_t dev, link_state_t state)
{
    lock();
    s_link[dev] = state;
    brew_set_connected(&s_brew, dev, state == LINK_READY);
    unlock();
}

static void on_notify(device_id_t dev, const uint8_t *buf, size_t len)
{
    if (dev == DEV_BOOKOO) {
        float bar;
        int battery_pct;
        if (bookoo_parse(buf, len, &bar, &battery_pct)) {
            lock();
            brew_set_pressure(&s_brew, bar);
            brew_set_battery(&s_brew, dev, battery_pct);
            unlock();
        }
        return;
    }
    scale_frame_t frame = {0};
    bool ok = dev == DEV_FELICITA ? felicita_parse(buf, len, &frame) : timemore_parse(buf, len, &frame);
    if (!ok) {
        return;
    }
    lock();
    if (frame.has_weight) {
        brew_set_weight_at(&s_brew, dev, frame.weight_g, now_ms());
    }
    if (frame.has_battery) {
        brew_set_battery(&s_brew, dev, frame.battery_pct);
    }
    unlock();
}

static void on_addr(device_id_t dev, bool has_addr, const ble_addr_t *addr)
{
    lock();
    s_cfg.has_addr[dev] = has_addr;
    s_cfg.addr[dev] = *addr;
    unlock();
    save_config();
}

static void on_seen(device_id_t dev, int rssi)
{
    int64_t now = now_ms();
    lock();
    s_seen_ms[dev] = now;
    s_rssi[dev] = rssi;
    unlock();
}

static void on_discovering(bool discovering)
{
    lock();
    s_discovering = discovering;
    unlock();
}

void app_state_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(settings_load(&s_cfg));
    brew_init(&s_brew, &s_cfg.brew, s_cfg.brew_scale);
    brew_set_mode(&s_brew, settings_load_mode());
    brew_set_pressure_offset(&s_brew, settings_load_pressure_offset());

    const ble_link_callbacks_t callbacks = {
        .on_state = on_link_state,
        .on_notify = on_notify,
        .on_addr = on_addr,
        .on_seen = on_seen,
        .on_discovering = on_discovering,
    };
    s_standby = settings_load_standby();
    ESP_LOGI(TAG, "standby %s", s_standby ? "on: devices stay disconnected" : "off");
    settings_load_history(&s_history);
    s_history_save_lock = xSemaphoreCreateMutex();
    ble_link_start(&callbacks, s_cfg.has_addr, s_cfg.addr, !s_standby);
}

static void send_scale_cmd(device_id_t scale, scale_cmd_t cmd)
{
    uint8_t buf[16];
    size_t len = device_scale_cmd(scale, cmd, buf, sizeof buf);
    if (len > 0 && !ble_link_write(scale, buf, len)) {
        ESP_LOGW(TAG, "%s did not accept command %d", device_desc(scale)->label, cmd);
    }
}

static void run_actions(device_id_t scale, unsigned actions)
{
    if (actions & BREW_ACT_TARE) {
        send_scale_cmd(scale, SCALE_CMD_TARE);
    }
    if (actions & BREW_ACT_TIMER_RESET) {
        send_scale_cmd(scale, SCALE_CMD_TIMER_RESET);
    }
    if (actions & BREW_ACT_TIMER_START) {
        send_scale_cmd(scale, SCALE_CMD_TIMER_START);
    }
    if (actions & BREW_ACT_TIMER_STOP) {
        send_scale_cmd(scale, SCALE_CMD_TIMER_STOP);
    }
}

static void fill_dose(brew_record_t *record, const brew_t *b)
{
    record->dose_dg = history_grams_to_dg(b->has_dose, b->dose_g);
    record->output_dg = history_grams_to_dg(b->has_brew, b->brew_g);
}

static void mark_history_changed(int64_t now)
{
    s_history_dirty = true;
    s_history_changed_ms = now;
}

/* Called with the lock held after every tick. */
static void track_history(int64_t now)
{
    const brew_t *b = &s_brew;
    bool new_shot = b->shot_id != s_seen_shot_id;
    if (new_shot) {
        s_open_record_shot_id = 0;
    }
    /* Continue resumes the same shot id, so only a new id starts a new recording. */
    if (b->shot == SHOT_RUNNING && (new_shot || !s_recorder.active)) {
        int64_t started_at = rtc_time_valid() ? (int64_t)time(NULL) - brew_elapsed_ms(b, now) / 1000 : 0;
        recorder_begin(&s_recorder, started_at, (uint8_t)b->brew_scale, (uint8_t)b->mode, b->pressure_offset_bar);
    }
    if (b->shot == SHOT_PAUSED) {
        /* kept open: Continue carries on recording, Finish saves it */
    } else if (b->shot == SHOT_RUNNING) {
        float line = b->mode == BREW_MODE_ESPRESSO ? b->pressure_bar
                     : b->mode == BREW_MODE_FILTER ? brew_flow_g_s(b, now)
                                                   : 0;
        float weight = b->connected[b->brew_scale] ? b->weight_g[b->brew_scale] : NAN;
        recorder_sample(&s_recorder, brew_elapsed_ms(b, now), line, weight);
    } else if (s_recorder.active) {
        brew_record_t record;
        if (recorder_finish(&s_recorder, brew_elapsed_ms(b, now), &record)) {
            fill_dose(&record, b);
            history_push(&s_history, &record);
            s_open_record_shot_id = b->shot_id;
            mark_history_changed(now);
        }
    }
    /* Doses entered after the shot still reach its record until Ready, the next shot or a reset. */
    if (s_open_record_shot_id == b->shot_id && b->shot == SHOT_DONE && s_history.count > 0) {
        brew_record_t *newest = &s_history.records[0];
        brew_record_t updated = *newest;
        fill_dose(&updated, b);
        if (updated.dose_dg != newest->dose_dg ||
            updated.output_dg != newest->output_dg) {
            *newest = updated;
            mark_history_changed(now);
        }
    }
    s_seen_shot = b->shot;
    s_seen_shot_id = b->shot_id;
}

static void save_history_if_changed(int64_t settle_ms)
{
    static history_t snapshot;
    xSemaphoreTake(s_history_save_lock, portMAX_DELAY);
    lock();
    bool dirty = s_history_dirty && now_ms() - s_history_changed_ms >= settle_ms;
    if (dirty) {
        s_history_dirty = false;
        snapshot = s_history;
    }
    unlock();
    if (dirty) {
        esp_err_t err = settings_save_history(&snapshot);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "saving shot history failed: %s", esp_err_to_name(err));
        }
    }
    xSemaphoreGive(s_history_save_lock);
}

void app_history_snapshot(history_t *out)
{
    lock();
    *out = s_history;
    unlock();
}

void app_history_remove(uint32_t shot_number)
{
    lock();
    if (s_history.count > 0 && s_history.records[0].shot_number == shot_number) {
        s_open_record_shot_id = 0; /* the current shot's dose no longer has a record to update */
    }
    if (history_remove(&s_history, shot_number)) {
        s_history_dirty = true;
    }
    unlock();
    save_history_if_changed(0);
}

void app_history_clear(void)
{
    lock();
    history_clear(&s_history);
    s_open_record_shot_id = 0;
    s_history_dirty = true;
    unlock();
    save_history_if_changed(0);
}

/* Called with the lock held. */
static void fill_view(app_view_t *view)
{
    view->brew = s_brew;
    for (int d = 0; d < DEV_COUNT; d++) {
        view->link[d] = s_link[d];
        view->has_addr[d] = s_cfg.has_addr[d];
        view->seen_ms[d] = s_seen_ms[d];
        view->rssi[d] = s_rssi[d];
    }
    view->discovering = s_discovering;
    view->standby = s_standby;
}

void app_view(app_view_t *view)
{
    int64_t now = now_ms();
    lock();
    fill_view(view);
    unlock();
    view->now_ms = now;
}

void app_tick(app_view_t *view)
{
    int64_t now = now_ms();
    lock();
    unsigned actions = brew_tick(&s_brew, now);
    track_history(now);
    device_id_t scale = s_brew.brew_scale;
    fill_view(view);
    unlock();
    view->now_ms = now;
    run_actions(scale, actions);
    save_history_if_changed(HISTORY_SETTLE_MS);
}

void app_begin(void)
{
    int64_t now = now_ms();
    lock();
    unsigned actions = brew_begin(&s_brew, now);
    device_id_t scale = s_brew.brew_scale;
    unlock();
    run_actions(scale, actions);
}

void app_cancel(void)
{
    lock();
    brew_cancel(&s_brew);
    unlock();
}

void app_stop(void)
{
    int64_t now = now_ms();
    lock();
    unsigned actions = brew_stop(&s_brew, now);
    device_id_t scale = s_brew.brew_scale;
    unlock();
    run_actions(scale, actions);
}

void app_continue(void)
{
    lock();
    unsigned actions = brew_continue(&s_brew);
    device_id_t scale = s_brew.brew_scale;
    unlock();
    run_actions(scale, actions);
}

void app_finish(void)
{
    lock();
    brew_finish(&s_brew);
    unlock();
}

float app_pressure_offset(void)
{
    lock();
    float bar = s_brew.pressure_offset_bar;
    unlock();
    return bar;
}

void app_set_pressure_offset(float bar)
{
    lock();
    brew_set_pressure_offset(&s_brew, bar);
    bar = s_brew.pressure_offset_bar;
    unlock();
    esp_err_t err = settings_save_pressure_offset(bar);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving the pressure offset failed: %s", esp_err_to_name(err));
    }
}

void app_tare(void)
{
    lock();
    device_id_t scale = s_brew.brew_scale;
    unlock();
    send_scale_cmd(scale, SCALE_CMD_TARE);
}

void app_register_dose(void)
{
    lock();
    brew_register_dose(&s_brew);
    unlock();
}

void app_set_dose(bool has_dose, float dose_g)
{
    lock();
    brew_set_dose(&s_brew, has_dose, dose_g);
    unlock();
}

void app_reset(void)
{
    lock();
    unsigned actions = brew_reset(&s_brew);
    device_id_t scale = s_brew.brew_scale;
    unlock();
    run_actions(scale, actions);
}

void app_select_brew_scale(device_id_t dev)
{
    lock();
    bool changed = !brew_busy(&s_brew) && s_brew.brew_scale != dev;
    if (changed) {
        brew_set_brew_scale(&s_brew, dev);
        s_cfg.brew_scale = dev;
    }
    unlock();
    if (changed) {
        save_config();
    }
}

void app_set_mode(brew_mode_t mode)
{
    lock();
    bool changed = !brew_busy(&s_brew) && s_brew.mode != mode;
    if (changed) {
        brew_set_mode(&s_brew, mode);
    }
    unlock();
    if (changed) {
        esp_err_t err = settings_save_mode(mode);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "saving the brew mode failed: %s", esp_err_to_name(err));
        }
    }
}

void app_update_brew_settings(const brew_settings_t *settings)
{
    lock();
    s_brew.cfg = *settings;
    s_cfg.brew = *settings;
    unlock();
}

void app_save_settings(void)
{
    save_config();
}

void app_set_standby(bool standby)
{
    lock();
    s_standby = standby;
    unlock();
    ble_link_set_active(!standby);
    esp_err_t err = settings_save_standby(standby);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving standby failed: %s", esp_err_to_name(err));
    }
}

void app_discover(void)
{
    ble_link_discover(DISCOVERY_MS);
}

void app_connect(device_id_t dev)
{
    ble_link_connect(dev);
}

void app_disconnect(device_id_t dev)
{
    ble_link_disconnect(dev);
}

bool app_forget(device_id_t dev)
{
    return ble_link_forget(dev);
}
