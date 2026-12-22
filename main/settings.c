#include "settings.h"

#include <math.h>
#include <string.h>

#include "nvs.h"

/* Predates the project name; renaming it would lose the settings and shots on boards already in use. */
#define NVS_NAMESPACE "coffee"
#define NVS_KEY "config"
#define CONFIG_VERSION 1u

typedef struct {
    uint32_t version;
    app_config_t cfg;
} stored_config_t;

void settings_defaults(app_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->brew = (brew_settings_t){
        .auto_start = true,
        .start_bar = 0.5f,
        .start_hold_ms = 300,
        .tare_on_start = false,
        .auto_stop = true,
        .stop_bar = 0.3f,
        .stop_hold_ms = 2000,
    };
    cfg->brew_scale = DEV_FELICITA;
}

esp_err_t settings_load(app_config_t *cfg)
{
    settings_defaults(cfg);
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    stored_config_t stored;
    size_t len = sizeof stored;
    err = nvs_get_blob(nvs, NVS_KEY, &stored, &len);
    nvs_close(nvs);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        return ESP_OK;
    }
    if (err != ESP_OK) {
        return err;
    }
    if (len == sizeof stored && stored.version == CONFIG_VERSION) {
        *cfg = stored.cfg;
    }
    return ESP_OK;
}

esp_err_t settings_save(const app_config_t *cfg)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    stored_config_t stored = {.version = CONFIG_VERSION, .cfg = *cfg};
    err = nvs_set_blob(nvs, NVS_KEY, &stored, sizeof stored);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

#define NVS_KEY_STANDBY "standby"

bool settings_load_standby(void)
{
    nvs_handle_t nvs;
    uint8_t standby = 0;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_u8(nvs, NVS_KEY_STANDBY, &standby);
        nvs_close(nvs);
    }
    return standby != 0;
}

esp_err_t settings_save_standby(bool standby)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(nvs, NVS_KEY_STANDBY, standby ? 1 : 0);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

#define NVS_KEY_HISTORY "history"
#define HISTORY_VERSION 1u

typedef struct {
    uint32_t version;
    history_t history;
} stored_history_t;

void settings_load_history(history_t *history)
{
    history_init(history);
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return;
    }
    static stored_history_t stored;
    size_t len = sizeof stored;
    if (nvs_get_blob(nvs, NVS_KEY_HISTORY, &stored, &len) == ESP_OK && len == sizeof stored &&
        stored.version == HISTORY_VERSION) {
        *history = stored.history;
    }
    nvs_close(nvs);
}

esp_err_t settings_save_history(const history_t *history)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    static stored_history_t stored;
    stored.version = HISTORY_VERSION;
    stored.history = *history;
    err = nvs_set_blob(nvs, NVS_KEY_HISTORY, &stored, sizeof stored);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

#define NVS_KEY_BRIGHTNESS "brightness"
#define NVS_KEY_ROTATION "rotation"

void settings_load_display(uint8_t *brightness_pct, uint8_t *rotation)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return;
    }
    nvs_get_u8(nvs, NVS_KEY_BRIGHTNESS, brightness_pct);
    nvs_get_u8(nvs, NVS_KEY_ROTATION, rotation);
    nvs_close(nvs);
}

esp_err_t settings_save_display(uint8_t brightness_pct, uint8_t rotation)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(nvs, NVS_KEY_BRIGHTNESS, brightness_pct);
    if (err == ESP_OK) {
        err = nvs_set_u8(nvs, NVS_KEY_ROTATION, rotation);
    }
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

#define NVS_KEY_UTC_OFFSET "utc_offset"

int settings_load_utc_offset_min(void)
{
    int16_t offset = 0;
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_i16(nvs, NVS_KEY_UTC_OFFSET, &offset);
        nvs_close(nvs);
    }
    return offset;
}

esp_err_t settings_save_utc_offset_min(int offset_min)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_i16(nvs, NVS_KEY_UTC_OFFSET, (int16_t)offset_min);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

#define NVS_KEY_MODE "mode"

brew_mode_t settings_load_mode(void)
{
    uint8_t mode = BREW_MODE_ESPRESSO;
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_u8(nvs, NVS_KEY_MODE, &mode);
        nvs_close(nvs);
    }
    return mode == BREW_MODE_POUR_OVER ? BREW_MODE_POUR_OVER : BREW_MODE_ESPRESSO;
}

esp_err_t settings_save_mode(brew_mode_t mode)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(nvs, NVS_KEY_MODE, (uint8_t)mode);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}

#define NVS_KEY_PRESSURE_OFFSET "p_offset"

/* Stored in hundredths of a bar. */
float settings_load_pressure_offset(void)
{
    int16_t centibar = 0;
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) == ESP_OK) {
        nvs_get_i16(nvs, NVS_KEY_PRESSURE_OFFSET, &centibar);
        nvs_close(nvs);
    }
    return centibar / 100.0f;
}

esp_err_t settings_save_pressure_offset(float bar)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_i16(nvs, NVS_KEY_PRESSURE_OFFSET, (int16_t)lroundf(bar * 100));
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }
    nvs_close(nvs);
    return err;
}
