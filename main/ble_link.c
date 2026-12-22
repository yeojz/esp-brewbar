#include "ble_link.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "devices.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"

static const char *TAG = "ble_link";

#define NO_CONN 0xffff
#define CONNECT_TIMEOUT_MS 8000
#define INIT_STEP_MS 250
#define RETRY_MS 500
#define CCCD_UUID 0x2902
#define MAX_NOTIFY_LEN 64

typedef struct {
    volatile bool want;
    volatile bool forget_requested;
    volatile int64_t forget_after_us;
    link_state_t state;
    uint16_t conn;
    bool has_addr;
    ble_addr_t addr;
    bool service_found;
    uint16_t service_start;
    uint16_t service_end;
    uint16_t notify_val;
    uint16_t notify_end;
    uint16_t write_val;
    uint16_t cccd;
    unsigned init_step;
    struct ble_npl_callout init_timer;
} link_t;

static link_t s_links[DEV_COUNT];
static ble_link_callbacks_t s_callbacks;
static uint8_t s_own_addr_type;
static bool s_synced;
static int s_connecting = -1;
static struct ble_npl_event s_kick_event;
static struct ble_npl_callout s_kick_timer;
static volatile int64_t s_discovery_until_us;
static volatile bool s_active;
static volatile bool s_resume_requested;
static bool s_reported_discovering;

/* Provided by the NimBLE port; it has no public header. */
void ble_store_config_init(void);

static void kick(void);
static int conn_event(struct ble_gap_event *event, void *arg);

static void set_state(device_id_t dev, link_state_t state)
{
    if (s_links[dev].state == state) {
        return;
    }
    s_links[dev].state = state;
    ESP_LOGD(TAG, "%s state %d", device_desc(dev)->label, state);
    s_callbacks.on_state(dev, state);
}

static void kick_later(uint32_t ms)
{
    ble_npl_callout_reset(&s_kick_timer, ble_npl_time_ms_to_ticks32(ms));
}

static void post_kick(void)
{
    ble_npl_eventq_put(nimble_port_get_dflt_eventq(), &s_kick_event);
}

static void abort_link(device_id_t dev, const char *reason)
{
    ESP_LOGW(TAG, "%s: %s", device_desc(dev)->label, reason);
    ble_gap_terminate(s_links[dev].conn, BLE_ERR_REM_USER_CONN_TERM);
}

static void lowercase_name(const struct ble_hs_adv_fields *fields, char *out, size_t cap)
{
    size_t n = fields->name_len < cap - 1 ? fields->name_len : cap - 1;
    for (size_t i = 0; i < n; i++) {
        out[i] = (char)tolower(fields->name[i]);
    }
    out[n] = '\0';
}

static bool addr_in_use(const ble_addr_t *addr)
{
    for (int d = 0; d < DEV_COUNT; d++) {
        if (s_links[d].conn != NO_CONN && ble_addr_cmp(&s_links[d].addr, addr) == 0) {
            return true;
        }
    }
    return false;
}

static bool name_is_known(const char *name)
{
    for (int d = 0; name[0] != '\0' && d < DEV_COUNT; d++) {
        if (device_desc(d)->name_matches(name)) {
            return true;
        }
    }
    return false;
}

#define SEEN_MAX 64

/* Logs each advertiser once, and again when its name first appears, so an unrecognised device can be identified. */
static void log_new_advertiser(const struct ble_gap_disc_desc *desc, const struct ble_hs_adv_fields *fields,
                               const char *name)
{
    static ble_addr_t seen[SEEN_MAX];
    static bool seen_named[SEEN_MAX];
    static int seen_count;
    int slot = -1;
    for (int i = 0; i < seen_count; i++) {
        if (ble_addr_cmp(&seen[i], &desc->addr) == 0) {
            slot = i;
            break;
        }
    }
    bool named = name[0] != '\0';
    if (slot >= 0 && (seen_named[slot] || !named)) {
        return;
    }
    if (slot < 0 && seen_count < SEEN_MAX) {
        slot = seen_count++;
        seen[slot] = desc->addr;
    }
    if (slot >= 0) {
        seen_named[slot] = named;
    }
    char uuids[48] = "";
    size_t used = 0;
    for (int i = 0; fields && i < fields->num_uuids16 && used < sizeof uuids - 6; i++) {
        used += snprintf(uuids + used, sizeof uuids - used, "%04x ", fields->uuids16[i].value);
    }
    const uint8_t *a = desc->addr.val;
    ESP_LOGD(TAG, "seen \"%s\" %02x:%02x:%02x:%02x:%02x:%02x type %d rssi %d uuids16 [%s] mfg %d", name, a[5], a[4],
             a[3], a[2], a[1], a[0], desc->addr.type, desc->rssi, uuids, fields ? fields->mfg_data_len : -1);
}

static int identify_advert(const struct ble_gap_disc_desc *desc)
{
    char name[32] = "";
    struct ble_hs_adv_fields fields;
    bool parsed = ble_hs_adv_parse_fields(&fields, desc->data, desc->length_data) == 0;
    if (parsed && fields.name_len > 0) {
        lowercase_name(&fields, name, sizeof name);
    }
    log_new_advertiser(desc, parsed ? &fields : NULL, name);
    for (int d = 0; d < DEV_COUNT; d++) {
        const link_t *l = &s_links[d];
        if (l->conn != NO_CONN) {
            continue;
        }
        if (l->has_addr) {
            if (ble_addr_cmp(&desc->addr, &l->addr) == 0) {
                return d;
            }
        } else if (name[0] != '\0' && device_desc(d)->name_matches(name) && !addr_in_use(&desc->addr)) {
            return d;
        }
    }
    for (int d = 0; parsed && d < DEV_COUNT; d++) {
        const link_t *l = &s_links[d];
        if (l->conn != NO_CONN || l->has_addr || !device_desc(d)->match_advertised_service ||
            addr_in_use(&desc->addr) || name_is_known(name)) {
            continue;
        }
        for (int i = 0; i < fields.num_uuids16; i++) {
            if (fields.uuids16[i].value == device_desc(d)->service_uuid) {
                return d;
            }
        }
    }
    return -1;
}

static void connect_to(device_id_t dev, const ble_addr_t *addr)
{
    ble_gap_disc_cancel();
    int rc = ble_gap_connect(s_own_addr_type, addr, CONNECT_TIMEOUT_MS, NULL, conn_event,
                             (void *)(intptr_t)dev);
    if (rc != 0) {
        ESP_LOGW(TAG, "connect %s failed to start: %d", device_desc(dev)->label, rc);
        kick_later(RETRY_MS);
        return;
    }
    s_connecting = dev;
    set_state(dev, LINK_CONNECTING);
}

static int scan_event(struct ble_gap_event *event, void *arg)
{
    if (event->type == BLE_GAP_EVENT_DISC && s_connecting < 0) {
        int dev = identify_advert(&event->disc);
        if (dev < 0) {
            return 0;
        }
        s_callbacks.on_seen(dev, event->disc.rssi);
        if (s_links[dev].state == LINK_SEARCHING) {
            connect_to(dev, &event->disc.addr);
        }
    } else if (event->type == BLE_GAP_EVENT_DISC_COMPLETE) {
        kick_later(RETRY_MS);
    }
    return 0;
}

static void start_scan(void)
{
    /* Active scan so names in scan responses are seen; no duplicate filter so a scan response is not dropped. */
    struct ble_gap_disc_params params = {
        .itvl = 0,
        .window = 0,
        .filter_policy = 0,
        .limited = 0,
        .passive = 0,
        .filter_duplicates = 0,
    };
    int rc = ble_gap_disc(s_own_addr_type, BLE_HS_FOREVER, &params, scan_event, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "scan failed to start: %d", rc);
        kick_later(RETRY_MS * 2);
    }
}

static void go_quiet(void)
{
    for (int d = 0; d < DEV_COUNT; d++) {
        link_t *l = &s_links[d];
        l->want = false;
        if (l->conn != NO_CONN) {
            ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM);
        } else if (s_connecting == d) {
            ble_gap_conn_cancel();
        } else {
            set_state(d, LINK_OFF);
        }
    }
    if (ble_gap_disc_active()) {
        ble_gap_disc_cancel();
    }
}

static void kick(void)
{
    if (!s_synced) {
        return;
    }
    if (!s_active) {
        go_quiet();
        return;
    }
    if (s_resume_requested) {
        s_resume_requested = false;
        for (int d = 0; d < DEV_COUNT; d++) {
            s_links[d].want = s_links[d].has_addr;
        }
    }
    bool need_scan = false;
    for (int d = 0; d < DEV_COUNT; d++) {
        link_t *l = &s_links[d];
        if (l->forget_requested && esp_timer_get_time() >= l->forget_after_us) {
            l->forget_requested = false;
            l->want = false;
            l->has_addr = false;
            ble_store_util_delete_peer(&l->addr);
            s_callbacks.on_addr(d, false, &l->addr);
        }
        if (!l->want) {
            if (l->conn != NO_CONN) {
                ble_gap_terminate(l->conn, BLE_ERR_REM_USER_CONN_TERM);
            } else if (s_connecting == d) {
                ble_gap_conn_cancel();
            } else {
                set_state(d, LINK_OFF);
            }
            continue;
        }
        if (l->state == LINK_OFF) {
            set_state(d, LINK_SEARCHING);
        }
        need_scan = need_scan || l->state == LINK_SEARCHING;
    }
    int64_t discovery_left_us = s_discovery_until_us - esp_timer_get_time();
    bool discovering = discovery_left_us > 0;
    if (discovering != s_reported_discovering) {
        s_reported_discovering = discovering;
        s_callbacks.on_discovering(discovering);
    }
    if (discovering) {
        need_scan = true;
        kick_later((uint32_t)(discovery_left_us / 1000) + 50);
    }
    if (s_connecting >= 0) {
        return;
    }
    if (need_scan && !ble_gap_disc_active()) {
        start_scan();
    } else if (!need_scan && ble_gap_disc_active()) {
        ble_gap_disc_cancel();
    }
}

static void kick_cb(struct ble_npl_event *ev)
{
    kick();
}

static void init_step_cb(struct ble_npl_event *ev)
{
    device_id_t dev = (device_id_t)(intptr_t)ble_npl_event_get_arg(ev);
    link_t *l = &s_links[dev];
    if (l->state != LINK_READY) {
        return;
    }
    uint8_t buf[32];
    size_t n = device_init_cmd(dev, l->init_step, buf, sizeof buf);
    if (n == 0) {
        return;
    }
    ble_link_write(dev, buf, n);
    l->init_step++;
    ble_npl_callout_reset(&l->init_timer, ble_npl_time_ms_to_ticks32(INIT_STEP_MS));
}

static int on_subscribed(uint16_t conn, const struct ble_gatt_error *error, struct ble_gatt_attr *attr,
                         void *arg)
{
    device_id_t dev = (device_id_t)(intptr_t)arg;
    if (error->status != 0) {
        abort_link(dev, "subscribe failed");
        return 0;
    }
    ESP_LOGI(TAG, "%s ready", device_desc(dev)->label);
    s_links[dev].init_step = 0;
    set_state(dev, LINK_READY);
    ble_npl_callout_reset(&s_links[dev].init_timer, ble_npl_time_ms_to_ticks32(INIT_STEP_MS));
    return 0;
}

static int on_descriptor(uint16_t conn, const struct ble_gatt_error *error, uint16_t chr_val_handle,
                         const struct ble_gatt_dsc *dsc, void *arg)
{
    device_id_t dev = (device_id_t)(intptr_t)arg;
    link_t *l = &s_links[dev];
    if (error->status == 0) {
        if (l->cccd == 0 && ble_uuid_u16(&dsc->uuid.u) == CCCD_UUID) {
            l->cccd = dsc->handle;
        }
        return 0;
    }
    if (error->status != BLE_HS_EDONE || l->cccd == 0) {
        abort_link(dev, "no notification descriptor");
        return 0;
    }
    static const uint8_t enable_notify[2] = {0x01, 0x00};
    if (ble_gattc_write_flat(conn, l->cccd, enable_notify, sizeof enable_notify, on_subscribed, arg) != 0) {
        abort_link(dev, "subscribe write failed");
    }
    return 0;
}

static int on_characteristic(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_chr *chr,
                             void *arg)
{
    device_id_t dev = (device_id_t)(intptr_t)arg;
    link_t *l = &s_links[dev];
    const device_desc_t *desc = device_desc(dev);
    if (error->status == 0) {
        if (l->notify_val != 0 && l->notify_end == 0) {
            l->notify_end = chr->def_handle - 1;
        }
        uint16_t uuid = ble_uuid_u16(&chr->uuid.u);
        if (uuid == desc->notify_uuid) {
            l->notify_val = chr->val_handle;
        }
        if (uuid == desc->write_uuid) {
            l->write_val = chr->val_handle;
        }
        return 0;
    }
    if (error->status != BLE_HS_EDONE || l->notify_val == 0 || l->write_val == 0) {
        abort_link(dev, "characteristics not found");
        return 0;
    }
    if (l->notify_end == 0) {
        l->notify_end = l->service_end;
    }
    if (l->notify_end <= l->notify_val ||
        ble_gattc_disc_all_dscs(conn, l->notify_val, l->notify_end, on_descriptor, arg) != 0) {
        abort_link(dev, "descriptor discovery failed");
    }
    return 0;
}

static int on_service(uint16_t conn, const struct ble_gatt_error *error, const struct ble_gatt_svc *svc,
                      void *arg)
{
    device_id_t dev = (device_id_t)(intptr_t)arg;
    link_t *l = &s_links[dev];
    if (error->status == 0) {
        l->service_found = true;
        l->service_start = svc->start_handle;
        l->service_end = svc->end_handle;
        return 0;
    }
    if (error->status != BLE_HS_EDONE || !l->service_found ||
        ble_gattc_disc_all_chrs(conn, l->service_start, l->service_end, on_characteristic, arg) != 0) {
        abort_link(dev, "service not found");
    }
    return 0;
}

static int on_mtu(uint16_t conn, const struct ble_gatt_error *error, uint16_t mtu, void *arg)
{
    device_id_t dev = (device_id_t)(intptr_t)arg;
    if (ble_gattc_disc_svc_by_uuid(conn, BLE_UUID16_DECLARE(device_desc(dev)->service_uuid), on_service, arg) !=
        0) {
        abort_link(dev, "service discovery failed");
    }
    return 0;
}

static void reset_handles(link_t *l)
{
    l->conn = NO_CONN;
    l->service_found = false;
    l->service_start = 0;
    l->service_end = 0;
    l->notify_val = 0;
    l->notify_end = 0;
    l->write_val = 0;
    l->cccd = 0;
}

static void start_discovery(device_id_t dev, uint16_t conn)
{
    if (ble_gattc_exchange_mtu(conn, on_mtu, (void *)(intptr_t)dev) != 0) {
        on_mtu(conn, NULL, 0, (void *)(intptr_t)dev);
    }
}

static void on_connected(device_id_t dev, uint16_t conn)
{
    link_t *l = &s_links[dev];
    l->conn = conn;
    struct ble_gap_conn_desc conn_desc;
    if (ble_gap_conn_find(conn, &conn_desc) == 0) {
        l->addr = conn_desc.peer_id_addr;
        if (!l->has_addr) {
            l->has_addr = true;
            s_callbacks.on_addr(dev, true, &l->addr);
        }
    }
    if (device_desc(dev)->requires_encryption) {
        if (ble_gap_security_initiate(conn) != 0) {
            abort_link(dev, "pairing failed to start");
        }
        return;
    }
    start_discovery(dev, conn);
}

static int conn_event(struct ble_gap_event *event, void *arg)
{
    device_id_t dev = (device_id_t)(intptr_t)arg;
    link_t *l = &s_links[dev];
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        s_connecting = -1;
        if (event->connect.status == 0) {
            on_connected(dev, event->connect.conn_handle);
        } else {
            ESP_LOGW(TAG, "%s connect failed: %d", device_desc(dev)->label, event->connect.status);
            set_state(dev, l->want ? LINK_SEARCHING : LINK_OFF);
        }
        kick_later(RETRY_MS);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "%s disconnected: %d", device_desc(dev)->label, event->disconnect.reason);
        /* A link that drops while being set up reports only this event, never a connect event. */
        if (s_connecting == (int)dev) {
            s_connecting = -1;
        }
        ble_npl_callout_stop(&l->init_timer);
        reset_handles(l);
        set_state(dev, l->want ? LINK_SEARCHING : LINK_OFF);
        kick_later(RETRY_MS);
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (event->enc_change.status == 0) {
            ESP_LOGI(TAG, "%s link encrypted", device_desc(dev)->label);
            start_discovery(dev, event->enc_change.conn_handle);
        } else {
            ESP_LOGW(TAG, "%s pairing failed: %d", device_desc(dev)->label, event->enc_change.status);
            abort_link(dev, "pairing failed");
        }
        break;
    case BLE_GAP_EVENT_REPEAT_PAIRING: {
        /* The scale lost its keys (reset or paired elsewhere): drop ours and pair again. */
        struct ble_gap_conn_desc conn_desc;
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &conn_desc) == 0) {
            ble_store_util_delete_peer(&conn_desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    }
    case BLE_GAP_EVENT_NOTIFY_RX:
        if (event->notify_rx.attr_handle == l->notify_val) {
            uint8_t buf[MAX_NOTIFY_LEN];
            uint16_t len = OS_MBUF_PKTLEN(event->notify_rx.om);
            if (len > sizeof buf) {
                len = sizeof buf;
            }
            if (os_mbuf_copydata(event->notify_rx.om, 0, len, buf) == 0) {
                s_callbacks.on_notify(dev, buf, len);
            }
        }
        break;
    default:
        break;
    }
    return 0;
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_own_addr_type);
    s_synced = true;
    kick();
}

static void on_reset(int reason)
{
    ESP_LOGW(TAG, "host reset: %d", reason);
    s_synced = false;
}

static void host_task(void *param)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_link_start(const ble_link_callbacks_t *callbacks, const bool has_addr[DEV_COUNT],
                    const ble_addr_t addr[DEV_COUNT], bool active)
{
    s_callbacks = *callbacks;
    s_active = active;
    ESP_ERROR_CHECK(nimble_port_init());

    struct ble_npl_eventq *queue = nimble_port_get_dflt_eventq();
    ble_npl_event_init(&s_kick_event, kick_cb, NULL);
    ble_npl_callout_init(&s_kick_timer, queue, kick_cb, NULL);
    for (int d = 0; d < DEV_COUNT; d++) {
        link_t *l = &s_links[d];
        reset_handles(l);
        l->state = LINK_OFF;
        l->has_addr = has_addr[d];
        l->addr = addr[d];
        l->want = has_addr[d];
        ble_npl_callout_init(&l->init_timer, queue, init_step_cb, (void *)(intptr_t)d);
    }

    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    /* Just Works bonding with secure connections, as the scale has no display or keypad. */
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
}

void ble_link_set_active(bool active)
{
    s_resume_requested = active && !s_active;
    s_active = active;
    post_kick();
}

void ble_link_discover(uint32_t duration_ms)
{
    s_discovery_until_us = esp_timer_get_time() + (int64_t)duration_ms * 1000;
    post_kick();
}

void ble_link_connect(device_id_t dev)
{
    s_links[dev].want = true;
    post_kick();
}

void ble_link_disconnect(device_id_t dev)
{
    s_links[dev].want = false;
    post_kick();
}

#define FORGET_GRACE_MS 500

bool ble_link_forget(device_id_t dev)
{
    uint8_t buf[16];
    size_t len = device_forget_pairing_cmd(dev, buf, sizeof buf);
    bool told_device = len > 0 && ble_link_write(dev, buf, len);
    /* Keep the link up briefly so the device receives the command before we disconnect. */
    s_links[dev].forget_after_us = esp_timer_get_time() + (told_device ? FORGET_GRACE_MS * 1000 : 0);
    s_links[dev].forget_requested = true;
    if (told_device) {
        kick_later(FORGET_GRACE_MS + 50);
    } else {
        post_kick();
    }
    return told_device;
}

static int on_write_done(uint16_t conn, const struct ble_gatt_error *error, struct ble_gatt_attr *attr,
                         void *arg)
{
    if (error->status != 0) {
        ESP_LOGW(TAG, "write failed: %d", error->status);
    }
    return 0;
}

bool ble_link_write(device_id_t dev, const uint8_t *buf, size_t len)
{
    const link_t *l = &s_links[dev];
    if (l->state != LINK_READY) {
        return false;
    }
    int rc = device_desc(dev)->write_without_response
                 ? ble_gattc_write_no_rsp_flat(l->conn, l->write_val, buf, len)
                 : ble_gattc_write_flat(l->conn, l->write_val, buf, len, on_write_done, NULL);
    return rc == 0;
}
