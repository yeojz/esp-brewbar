#pragma once

#include "lvgl.h"

#define COLOR_BG 0x111315
#define COLOR_PANEL 0x1c1f22
#define COLOR_TEXT 0xececec
#define COLOR_MUTED 0x9aa0a6
#define COLOR_PRESSURE 0xf08a3c
#define COLOR_WEIGHT 0x2ec4b6
#define COLOR_READY 0x4caf50
#define COLOR_BUSY 0xe0b040
#define COLOR_OFF 0x4a4f56
#define COLOR_STOP 0xd9534f
#define COLOR_BUTTON 0x2a2e33
#define COLOR_START 0x3d8b40
#define COLOR_STANDBY 0x6a9cf0

lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text);
lv_obj_t *make_button(lv_obj_t *parent, int32_t w, int32_t h, const char *text, lv_event_cb_t cb, void *user_data,
                      lv_obj_t **label_out);
lv_obj_t *make_panel(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h);

/* Modal message box; buttons added with add_dialog_button close it after running their callback. */
lv_obj_t *show_dialog(const char *title, const char *text);
lv_obj_t *add_dialog_button(lv_obj_t *box, const char *text, uint32_t color, lv_event_cb_t cb, void *user_data);

/* Full-screen panel with a title and a Done button, hidden until shown. Child 0 is the header. */
lv_obj_t *make_overlay(lv_obj_t *scr, const char *title, lv_event_cb_t on_close);
