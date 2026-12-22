#pragma once

#include <stdbool.h>

#include "brew.h"
#include "device_id.h"
#include "esp_err.h"
#include "history.h"
#include "host/ble_hs.h"

typedef struct {
    brew_settings_t brew;
    device_id_t brew_scale;
    bool has_addr[DEV_COUNT];
    ble_addr_t addr[DEV_COUNT];
} app_config_t;

void settings_defaults(app_config_t *cfg);

/* Falls back to defaults when nothing is stored or the stored layout is from another version. */
esp_err_t settings_load(app_config_t *cfg);
esp_err_t settings_save(const app_config_t *cfg);

void settings_load_history(history_t *history);
esp_err_t settings_save_history(const history_t *history);

/* Brightness in percent and rotation in quarter turns; leaves the values untouched when nothing is stored. */
void settings_load_display(uint8_t *brightness_pct, uint8_t *rotation);
esp_err_t settings_save_display(uint8_t brightness_pct, uint8_t rotation);

/* Minutes east of UTC; 0 when nothing is stored. */
int settings_load_utc_offset_min(void);
esp_err_t settings_save_utc_offset_min(int offset_min);

/* Bar added to pressure readings; 0 when nothing is stored. */
float settings_load_pressure_offset(void);
esp_err_t settings_save_pressure_offset(float bar);

brew_mode_t settings_load_mode(void);
esp_err_t settings_save_mode(brew_mode_t mode);

bool settings_load_standby(void);
esp_err_t settings_save_standby(bool standby);
