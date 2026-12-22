#pragma once

#include <stddef.h>

#include "lvgl.h"

/* Builds the Wi-Fi network picker and password entry screens. */
void ui_wifi_build(lv_obj_t *scr);
void ui_wifi_open(void);

/* Updates the Wi-Fi screens while one is open; call regularly. */
void ui_wifi_refresh(void);

/* One-line summary for the settings panel, such as "HomeNet, 192.168.1.20". */
void ui_wifi_describe(char *buf, size_t cap);
