#pragma once

#include <stddef.h>

#include "app_state.h"
#include "lvgl.h"

/* Builds the standby clock screen and the set-time screen. Build after every other screen so standby covers them. */
void ui_clock_build(lv_obj_t *scr);

/* Shows or hides standby to match the app state and keeps the clock current. */
void ui_clock_refresh(const app_view_t *view);

void ui_clock_open_time_setter(void);

/* Writes the current local date and time, or a prompt to set it. */
void ui_clock_describe_now(char *buf, size_t cap);
