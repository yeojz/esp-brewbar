#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "ble_link.h"
#include "brew.h"
#include "settings.h"

typedef struct {
    brew_t brew;
    link_state_t link[DEV_COUNT];
    bool has_addr[DEV_COUNT];
    int64_t seen_ms[DEV_COUNT]; /* 0 when not seen since boot */
    int rssi[DEV_COUNT];
    bool discovering;
    bool standby;
    int64_t now_ms;
} app_view_t;

void app_state_start(void);

/* Runs the shot logic, sends any scale commands it asks for, and returns a copy for the UI. */
void app_tick(app_view_t *view);

/* A copy of the current state with no side effects, for readers other than the screen. */
void app_view(app_view_t *view);

/* Gets ready for a shot, or starts it when there is nothing to wait for. */
void app_begin(void);
/* Leaves ready without starting a shot. */
void app_cancel(void);
/* Pauses a running shot. */
void app_stop(void);
/* Resume or end a paused shot. Finish saves it to the history, except in ratio mode, and clears it. */
void app_resume(void);
void app_finish(void);

/* Added to pressure readings to match a reference gauge; saved. */
float app_pressure_offset(void);
void app_set_pressure_offset(float bar);
void app_tare(void);
/* Saves the dose from the Timemore when connected, else from the brew scale. */
void app_register_dose(void);
void app_set_dose(bool has_dose, float dose_g);
void app_reset(void);
/* Both are ignored while ready, running or paused. */
void app_select_brew_scale(device_id_t dev);
void app_set_mode(brew_mode_t mode);
void app_update_brew_settings(const brew_settings_t *settings);
void app_save_settings(void);

void app_set_standby(bool standby);

/* Copies the saved shots, newest first. */
void app_history_snapshot(history_t *out);
void app_history_clear(void);
void app_history_remove(uint32_t shot_number);
void app_discover(void);
void app_connect(device_id_t dev);
void app_disconnect(device_id_t dev);
bool app_forget(device_id_t dev);
