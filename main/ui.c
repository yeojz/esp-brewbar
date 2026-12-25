#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_state.h"
#include "devices.h"
#include "display.h"
#include "lvgl.h"
#include "ui_clock.h"
#include "icons.h"
#include "rtc.h"
#include "rtc_regs.h"
#include "ui_history.h"
#include "ui_splash.h"
#include "ui_wifi.h"
#include "ui_widgets.h"

#define REFRESH_MS 100
#define SAMPLE_MS 200
#define CHART_POINTS 450 /* 90 s at one sample per 200 ms */
#define PRESSURE_MAX_BAR 12
#define WEIGHT_MIN_AXIS_G 60

/*
 * The bottom row swaps buttons under the finger: Save gives way to Ready, and Ready to Cancel. Taps this
 * soon after a swap are ignored, so a double tap never reaches the next button.
 */
#define ROW_SETTLE_MS 400

/* How long the timer reads Saved after a shot is saved and the screen cleared. */
#define SAVED_NOTE_MS 2000

/* The dose steps by 0.1 g, and by 0.5 g once a button has been held for a while. */
#define DOSE_FAST_AFTER 10
#define DOSE_MAX_DG 9999
#define DOSE_ESPRESSO_DG 180
#define DOSE_FILTER_DG 150

typedef enum {
    ROW_IDLE,
    ROW_READY,
    ROW_RUNNING,
    ROW_PAUSED,
} row_t;

typedef struct {
    lv_obj_t *ble_button;
    lv_obj_t *ble_label;
    lv_obj_t *timer_label;
    lv_obj_t *power_button;
    lv_obj_t *history_button;
    /* Every button above the bottom row: dimmed and disabled from Ready until the shot is finished. */
    lv_obj_t *shot_locked[10];
    int shot_locked_count;
    lv_obj_t *clock_value;
    lv_obj_t *wifi_value;
    lv_obj_t *tz_slider;
    lv_obj_t *tz_value;
    lv_obj_t *brightness_slider;
    lv_obj_t *brightness_value;
    lv_obj_t *rotation_slider;
    lv_obj_t *rotation_value;
    lv_obj_t *mode_label;
    lv_obj_t *scale_label;
    lv_obj_t *pressure_value;
    lv_obj_t *pressure_caption;
    lv_obj_t *line_axis_label;
    lv_obj_t *setup_panel;
    lv_obj_t *setup_scale_button[DEV_COUNT]; /* NULL for devices that are not scales */
    lv_obj_t *setup_mode_button[BREW_MODE_COUNT];
    lv_obj_t *setup_dose_label;
    lv_obj_t *setup_from_scale;
    int dose_repeats; /* steps made by the current hold */
    brew_mode_t shown_mode;
    lv_obj_t *weight_value;
    lv_obj_t *weight_caption;
    lv_obj_t *ratio_value;
    lv_obj_t *ratio_detail;
    lv_obj_t *chart;
    lv_chart_series_t *pressure_series;
    lv_chart_series_t *weight_series;
    lv_obj_t *weight_axis_label;
    lv_obj_t *start_button;
    lv_obj_t *start_label;
    lv_obj_t *dose_button;
    lv_obj_t *tare_button;
    /* Bottom row: everyday buttons, then Cancel while ready, Stop while brewing, and Dose, Resume and Save while stopped. */
    lv_obj_t *idle_row[5];
    row_t row;
    uint32_t row_since;
    lv_obj_t *cancel_button;
    lv_obj_t *cancel_hint;
    lv_obj_t *stop_button;
    lv_obj_t *resume_button;
    lv_obj_t *finish_button;
    lv_obj_t *finish_label;
    lv_obj_t *stopped_dose_button;
    lv_obj_t *dose_from_scale;
    bool saved_note;
    uint32_t saved_at;
    lv_obj_t *offset_slider;
    lv_obj_t *offset_value;

    lv_obj_t *devices_panel;
    lv_obj_t *device_status[DEV_COUNT];
    lv_obj_t *device_row[DEV_COUNT];
    lv_obj_t *device_toggle[DEV_COUNT];
    lv_obj_t *device_button_label[DEV_COUNT];
    lv_obj_t *device_forget[DEV_COUNT];
    lv_obj_t *scan_button;
    lv_obj_t *scan_label;

    lv_obj_t *settings_panel;

    lv_obj_t *dose_panel;
    lv_obj_t *dose_field;
    lv_obj_t *keyboard;
    brew_settings_t settings;

    app_view_t view;
    uint32_t chart_shot_id;
    int32_t last_sample;
    int32_t weight_axis_g;
} ui_t;

static ui_t s_ui;

static uint32_t link_color(link_state_t state)
{
    switch (state) {
    case LINK_READY:
        return COLOR_READY;
    case LINK_SEARCHING:
    case LINK_CONNECTING:
        return COLOR_BUSY;
    default:
        return COLOR_OFF;
    }
}

static const char *link_text(link_state_t state)
{
    switch (state) {
    case LINK_READY:
        return "Connected";
    case LINK_SEARCHING:
        return "Looking for it, turn it on";
    case LINK_CONNECTING:
        return "Connecting";
    default:
        return "Not connected";
    }
}

/* Events */

static void sync_settings_controls(void);
static void sync_display_controls(void);
static void show_time_zone(int32_t quarters);
static void build_offset_setting(lv_obj_t *overlay);
static void show_offset(int32_t tenths);

static void on_open_devices(lv_event_t *e)
{
    app_discover();
    lv_obj_remove_flag(s_ui.devices_panel, LV_OBJ_FLAG_HIDDEN);
}

static void on_scan(lv_event_t *e)
{
    app_discover();
}

static void on_close_devices(lv_event_t *e)
{
    lv_obj_add_flag(s_ui.devices_panel, LV_OBJ_FLAG_HIDDEN);
}

static void on_open_settings(lv_event_t *e)
{
    s_ui.settings = s_ui.view.brew.cfg;
    sync_settings_controls();
    lv_obj_remove_flag(s_ui.settings_panel, LV_OBJ_FLAG_HIDDEN);
}

static void on_close_settings(lv_event_t *e)
{
    app_save_settings();
    lv_obj_add_flag(s_ui.settings_panel, LV_OBJ_FLAG_HIDDEN);
}

static void refresh_setup(const app_view_t *v);

static bool row_settled(void)
{
    return lv_tick_elaps(s_ui.row_since) >= ROW_SETTLE_MS;
}

static void on_open_setup(lv_event_t *e)
{
    refresh_setup(&s_ui.view);
    lv_obj_remove_flag(s_ui.setup_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ui.setup_panel);
}

/* Steps through the connected scales; with none connected, opens the devices to connect one. */
static void on_next_scale(lv_event_t *e)
{
    const brew_t *b = &s_ui.view.brew;
    for (int step = 1; step <= DEV_COUNT; step++) {
        device_id_t dev = (device_id_t)((b->brew_scale + step) % DEV_COUNT);
        if (device_desc(dev)->is_scale && b->connected[dev]) {
            app_select_brew_scale(dev);
            return;
        }
    }
    on_open_devices(e);
}

static void on_dose(lv_event_t *e)
{
    if (row_settled()) {
        app_register_dose();
    }
}

static void on_tare(lv_event_t *e)
{
    if (row_settled()) {
        app_tare();
    }
}

static void on_resume(lv_event_t *e)
{
    if (row_settled()) {
        app_resume();
    }
}

/* Ratio mode saves nothing, and a shot too short is not worth keeping. */
static bool will_be_saved(const app_view_t *v)
{
    return v->brew.mode != BREW_MODE_RATIO && brew_elapsed_ms(&v->brew, v->now_ms) >= HISTORY_MIN_SHOT_MS;
}

static void on_finish(lv_event_t *e)
{
    if (row_settled()) {
        s_ui.saved_note = will_be_saved(&s_ui.view);
        s_ui.saved_at = lv_tick_get();
        app_finish();
    }
}

static void on_open_dose(lv_event_t *e);

static void on_stopped_dose(lv_event_t *e)
{
    if (row_settled()) {
        on_open_dose(e);
    }
}

static void on_begin(lv_event_t *e)
{
    if (row_settled()) {
        app_begin();
    }
}

static void on_cancel(lv_event_t *e)
{
    if (row_settled()) {
        app_cancel();
    }
}

static void on_stop(lv_event_t *e)
{
    if (row_settled()) {
        app_stop();
    }
}

static void lock_during_shot(lv_obj_t *obj)
{
    s_ui.shot_locked[s_ui.shot_locked_count++] = obj;
}

static void on_history(lv_event_t *e)
{
    ui_history_open();
}

static void on_power(lv_event_t *e)
{
    app_set_standby(true);
}

static void on_set_clock(lv_event_t *e)
{
    ui_clock_open_time_setter();
}

static void on_device_toggle(lv_event_t *e)
{
    device_id_t dev = (device_id_t)(intptr_t)lv_event_get_user_data(e);
    if (s_ui.view.link[dev] == LINK_OFF) {
        app_connect(dev);
    } else {
        app_disconnect(dev);
    }
}

static void on_forget_confirmed(lv_event_t *e)
{
    device_id_t dev = (device_id_t)(intptr_t)lv_event_get_user_data(e);
    if (app_forget(dev)) {
        return;
    }
    if (device_can_forget_pairing(dev)) {
        lv_obj_t *box = show_dialog("Only this board forgot it",
                                    "The scale was not connected, so it may still be paired with this board "
                                    "and refuse your phone. Connect it here and forget it again, or clear "
                                    "the pairing on the scale.");
        add_dialog_button(box, "OK", COLOR_BUTTON, NULL, NULL);
    }
}

static void on_device_forget(lv_event_t *e)
{
    device_id_t dev = (device_id_t)(intptr_t)lv_event_get_user_data(e);
    char text[200];
    bool releases_device = device_can_forget_pairing(dev);
    snprintf(text, sizeof text, "%s%s", "This board stops connecting to it until you connect it again.",
             releases_device ? " If it is connected, the scale also forgets this board and restarts, so your "
                               "phone can pair with it."
                             : "");
    char title[48];
    snprintf(title, sizeof title, "Forget %s?", device_desc(dev)->label);
    lv_obj_t *box = show_dialog(title, text);
    add_dialog_button(box, "Cancel", COLOR_BUTTON, NULL, NULL);
    add_dialog_button(box, "Forget", COLOR_STOP, on_forget_confirmed, (void *)(intptr_t)dev);
}

/* Main screen */

/* Easter egg: replays the start-up screen, which stays until tapped. */
static void on_timer_tapped(lv_event_t *e)
{
    ui_splash_open();
}

static void build_top_bar(lv_obj_t *scr)
{
    s_ui.ble_button = make_button(scr, 100, 48, "", on_open_devices, NULL, &s_ui.ble_label);
    lv_obj_set_pos(s_ui.ble_button, 8, 8);

    s_ui.timer_label = make_label(scr, &lv_font_montserrat_28, COLOR_TEXT, "0.0 s");
    lv_obj_align(s_ui.timer_label, LV_ALIGN_TOP_MID, 0, 16);
    lv_obj_set_ext_click_area(s_ui.timer_label, 14);
    lv_obj_add_event_cb(s_ui.timer_label, on_timer_tapped, LV_EVENT_CLICKED, NULL);

    s_ui.history_button = make_button(scr, 48, 48, LV_SYMBOL_LIST, on_history, NULL, NULL);
    lv_obj_set_pos(s_ui.history_button, 116, 8);

    s_ui.power_button = make_button(scr, 48, 48, "", on_power, NULL, NULL);
    lv_obj_t *moon = lv_image_create(s_ui.power_button);
    lv_image_set_src(moon, &icon_moon);
    lv_obj_set_style_image_recolor(moon, lv_color_hex(COLOR_STANDBY), 0);
    lv_obj_set_style_image_recolor_opa(moon, LV_OPA_COVER, 0);
    lv_obj_center(moon);
    lv_obj_set_pos(s_ui.power_button, 368, 8);

    lv_obj_t *settings = make_button(scr, 48, 48, LV_SYMBOL_SETTINGS, on_open_settings, NULL, NULL);
    lock_during_shot(s_ui.ble_button);
    lock_during_shot(s_ui.history_button);
    lock_during_shot(s_ui.power_button);
    lock_during_shot(settings);
    lv_obj_set_pos(settings, 424, 8);
}

static lv_obj_t *build_readout(lv_obj_t *scr, int32_t x, const char *caption, uint32_t color,
                               const lv_font_t *value_font, lv_obj_t **caption_out)
{
    lv_obj_t *panel = make_panel(scr, x, 64, 150, 124);
    lv_obj_t *cap = make_label(panel, &lv_font_montserrat_16, COLOR_MUTED, caption);
    lv_obj_align(cap, LV_ALIGN_TOP_LEFT, 0, 0);
    if (caption_out) {
        *caption_out = cap;
    }
    lv_obj_t *value = make_label(panel, value_font, color, "--");
    lv_obj_align(value, LV_ALIGN_LEFT_MID, 0, 8);
    return value;
}

static void build_readouts(lv_obj_t *scr)
{
    s_ui.pressure_value =
        build_readout(scr, 8, "Pressure, bar", COLOR_PRESSURE, &lv_font_montserrat_48, &s_ui.pressure_caption);
    s_ui.weight_value =
        build_readout(scr, 165, "Weight, g", COLOR_WEIGHT, &lv_font_montserrat_48, &s_ui.weight_caption);

    lv_obj_t *ratio_caption = NULL;
    s_ui.ratio_value = build_readout(scr, 322, "Ratio", COLOR_TEXT, &lv_font_montserrat_28, &ratio_caption);
    lv_obj_align(s_ui.ratio_value, LV_ALIGN_TOP_LEFT, 0, 26);
    lv_obj_t *panel = lv_obj_get_parent(s_ui.ratio_value);
    s_ui.ratio_detail = make_label(panel, &lv_font_montserrat_16, COLOR_MUTED, "Dose --\nOut --");
    lv_obj_align(s_ui.ratio_detail, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

static void build_chart(lv_obj_t *scr)
{
    lv_obj_t *panel = make_panel(scr, 8, 196, 464, 206);

    lv_obj_t *chart = lv_chart_create(panel);
    lv_obj_set_size(chart, 448, 166);
    lv_obj_align(chart, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart, CHART_POINTS);
    lv_chart_set_update_mode(chart, LV_CHART_UPDATE_MODE_CIRCULAR);
    lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y, 0, PRESSURE_MAX_BAR * 10);
    lv_chart_set_axis_range(chart, LV_CHART_AXIS_SECONDARY_Y, 0, WEIGHT_MIN_AXIS_G * 10);
    lv_chart_set_div_line_count(chart, 4, 6);
    lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(chart, 0, 0);
    lv_obj_set_style_line_color(chart, lv_color_hex(0x30353b), LV_PART_MAIN);
    lv_obj_set_style_size(chart, 0, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(chart, 3, LV_PART_ITEMS);

    s_ui.pressure_series = lv_chart_add_series(chart, lv_color_hex(COLOR_PRESSURE), LV_CHART_AXIS_PRIMARY_Y);
    s_ui.weight_series = lv_chart_add_series(chart, lv_color_hex(COLOR_WEIGHT), LV_CHART_AXIS_SECONDARY_Y);
    lv_chart_set_all_values(chart, s_ui.pressure_series, LV_CHART_POINT_NONE);
    lv_chart_set_all_values(chart, s_ui.weight_series, LV_CHART_POINT_NONE);
    s_ui.chart = chart;

    s_ui.line_axis_label = make_label(panel, &lv_font_montserrat_16, COLOR_PRESSURE, "12 bar");
    lv_obj_align(s_ui.line_axis_label, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *span = make_label(panel, &lv_font_montserrat_16, COLOR_MUTED, "90 s");
    lv_obj_align(span, LV_ALIGN_TOP_MID, 0, 0);
    s_ui.weight_axis_label = make_label(panel, &lv_font_montserrat_16, COLOR_WEIGHT, "60 g");
    lv_obj_align(s_ui.weight_axis_label, LV_ALIGN_TOP_RIGHT, 0, 0);

    s_ui.weight_axis_g = WEIGHT_MIN_AXIS_G;
    s_ui.last_sample = -1;
}

static void build_actions(lv_obj_t *scr)
{
    static const char *const labels[] = {"", "", "Dose", "Tare", "Ready"};
    static lv_event_cb_t const callbacks[] = {on_open_setup, on_next_scale, on_dose, on_tare, on_begin};
    static lv_obj_t **const label_outs[] = {&s_ui.mode_label, &s_ui.scale_label, NULL, NULL, &s_ui.start_label};
    for (int i = 0; i < 5; i++) {
        lv_obj_t *btn = make_button(scr, i == 4 ? 112 : 80, 62, labels[i], callbacks[i], NULL, label_outs[i]);
        lv_obj_set_pos(btn, 8 + i * 88, 410);
        s_ui.idle_row[i] = btn;
    }
    s_ui.dose_button = s_ui.idle_row[2];
    s_ui.tare_button = s_ui.idle_row[3];
    s_ui.start_button = s_ui.idle_row[4];
    lv_obj_set_style_bg_color(s_ui.start_button, lv_color_hex(COLOR_START), 0);

    lv_obj_t *label = NULL;
    s_ui.cancel_button = make_button(scr, 464, 62, "Cancel", on_cancel, NULL, &label);
    lv_obj_set_pos(s_ui.cancel_button, 8, 410);
    lv_obj_set_style_bg_color(s_ui.cancel_button, lv_color_hex(COLOR_BUSY), 0);
    lv_obj_set_style_text_color(label, lv_color_hex(COLOR_BG), 0);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, -11);
    s_ui.cancel_hint = make_label(s_ui.cancel_button, &lv_font_montserrat_16, COLOR_BG, "");
    lv_obj_align(s_ui.cancel_hint, LV_ALIGN_CENTER, 0, 12);
    lv_obj_add_flag(s_ui.cancel_button, LV_OBJ_FLAG_HIDDEN);

    s_ui.stop_button = make_button(scr, 464, 62, "Stop", on_stop, NULL, NULL);
    lv_obj_set_pos(s_ui.stop_button, 8, 410);
    lv_obj_set_style_bg_color(s_ui.stop_button, lv_color_hex(COLOR_STOP), 0);
    lv_obj_add_flag(s_ui.stop_button, LV_OBJ_FLAG_HIDDEN);

    s_ui.resume_button = make_button(scr, 228, 62, "Resume", on_resume, NULL, NULL);
    lv_obj_set_pos(s_ui.resume_button, 8, 410);
    lv_obj_set_style_bg_color(s_ui.resume_button, lv_color_hex(COLOR_START), 0);
    lv_obj_add_flag(s_ui.resume_button, LV_OBJ_FLAG_HIDDEN);

    s_ui.stopped_dose_button = make_button(scr, 112, 62, "Dose", on_stopped_dose, NULL, NULL);
    lv_obj_set_pos(s_ui.stopped_dose_button, 8, 410);
    lv_obj_add_flag(s_ui.stopped_dose_button, LV_OBJ_FLAG_HIDDEN);

    s_ui.finish_button = make_button(scr, 228, 62, "Save", on_finish, NULL, &s_ui.finish_label);
    lv_obj_set_pos(s_ui.finish_button, 244, 410);
    lv_obj_add_flag(s_ui.finish_button, LV_OBJ_FLAG_HIDDEN);
}

static void show_if(lv_obj_t *obj, bool visible)
{
    if (visible) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

static void set_available(lv_obj_t *button, bool available)
{
    lv_obj_set_state(button, LV_STATE_DISABLED, !available);
    lv_obj_set_style_opa(button, available ? LV_OPA_COVER : LV_OPA_40, 0);
}

/* Ratio mode has no pressure or flow, so its two tiles share the width. */
static void layout_for_mode(brew_mode_t mode)
{
    bool has_line = mode != BREW_MODE_RATIO;
    lv_obj_t *weight = lv_obj_get_parent(s_ui.weight_value);
    lv_obj_t *ratio = lv_obj_get_parent(s_ui.ratio_value);
    show_if(lv_obj_get_parent(s_ui.pressure_value), has_line);
    show_if(s_ui.line_axis_label, has_line);
    lv_chart_hide_series(s_ui.chart, s_ui.pressure_series, !has_line);
    lv_obj_set_width(weight, has_line ? 150 : 228);
    lv_obj_set_x(weight, has_line ? 165 : 8);
    lv_obj_set_width(ratio, has_line ? 150 : 228);
    lv_obj_set_x(ratio, has_line ? 322 : 244);

    /* With nothing to save there is no dose to add first, so Resume and Reset share the row. */
    lv_obj_set_width(s_ui.resume_button, has_line ? 168 : 228);
    lv_obj_set_x(s_ui.resume_button, has_line ? 128 : 8);
    lv_obj_set_width(s_ui.finish_button, has_line ? 168 : 228);
    lv_obj_set_x(s_ui.finish_button, has_line ? 304 : 244);
    s_ui.shown_mode = mode;
}

/* Overlays */

static void build_devices_panel(lv_obj_t *scr)
{
    lv_obj_t *overlay = make_overlay(scr, "Devices", on_close_devices);
    lv_obj_t *header = lv_obj_get_child(overlay, 0);
    s_ui.scan_button = make_button(header, 140, 48, "Scan", on_scan, NULL, &s_ui.scan_label);
    lv_obj_align(s_ui.scan_button, LV_ALIGN_RIGHT_MID, -110, 0);
    for (int d = 0; d < DEV_COUNT; d++) {
        lv_obj_t *row = lv_obj_create(overlay);
        s_ui.device_row[d] = row;
        lv_obj_set_size(row, LV_PCT(100), 104);
        lv_obj_set_style_bg_color(row, lv_color_hex(COLOR_PANEL), 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_radius(row, 12, 0);
        lv_obj_set_style_pad_all(row, 12, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

        /* Text stays left of the two buttons (140 + 52 wide, 10 apart) so it never runs under them. */
        lv_obj_t *name = make_label(row, &lv_font_montserrat_20, COLOR_TEXT, device_desc(d)->label);
        lv_obj_set_width(name, 220);
        lv_obj_align(name, LV_ALIGN_TOP_LEFT, 0, 0);
        s_ui.device_status[d] = make_label(row, &lv_font_montserrat_16, COLOR_MUTED, "");
        lv_obj_set_width(s_ui.device_status[d], 220);
        lv_label_set_long_mode(s_ui.device_status[d], LV_LABEL_LONG_WRAP);
        lv_obj_align(s_ui.device_status[d], LV_ALIGN_TOP_LEFT, 0, 30);

        lv_obj_t *toggle = make_button(row, 140, 52, "Connect", on_device_toggle, (void *)(intptr_t)d,
                                       &s_ui.device_button_label[d]);
        lv_obj_align(toggle, LV_ALIGN_RIGHT_MID, 0, 0);
        s_ui.device_toggle[d] = toggle;
        lv_obj_t *forget =
            make_button(row, 52, 52, LV_SYMBOL_TRASH, on_device_forget, (void *)(intptr_t)d, NULL);
        lv_obj_align(forget, LV_ALIGN_RIGHT_MID, -150, 0);
        s_ui.device_forget[d] = forget;
    }
    lv_obj_t *hint = make_label(overlay, &lv_font_montserrat_16, COLOR_MUTED,
                                "Wake a device and tap Scan. Devices you have connected before reconnect "
                                "on their own. The bin icon forgets a device so you can pair a different one.");
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    s_ui.devices_panel = overlay;
}

typedef enum {
    SET_AUTO_START,
    SET_START_BAR,
    SET_START_HOLD,
    SET_TARE_ON_START,
    SET_AUTO_STOP,
    SET_STOP_BAR,
    SET_STOP_HOLD,
} setting_id_t;

typedef struct {
    setting_id_t id;
    const char *title;
    bool is_switch;
    int32_t min;
    int32_t max;
    lv_obj_t *value_label;
    lv_obj_t *control;
} setting_row_t;

static setting_row_t s_rows[] = {
    {SET_AUTO_START, "Ready waits for pressure or a pour", true, 0, 0, NULL, NULL},
    {SET_START_BAR, "Start pressure", false, 2, 30, NULL, NULL},
    {SET_START_HOLD, "Pressure must hold for", false, 1, 20, NULL, NULL},
    {SET_TARE_ON_START, "Tare scale for each shot", true, 0, 0, NULL, NULL},
    {SET_AUTO_STOP, "Stop shot when pressure drops", true, 0, 0, NULL, NULL},
    {SET_STOP_BAR, "Stop pressure", false, 1, 10, NULL, NULL},
    {SET_STOP_HOLD, "Pressure must stay low for", false, 5, 50, NULL, NULL},
};

static int32_t setting_get(const brew_settings_t *s, setting_id_t id)
{
    switch (id) {
    case SET_AUTO_START:
        return s->auto_start;
    case SET_START_BAR:
        return (int32_t)lroundf(s->start_bar * 10);
    case SET_START_HOLD:
        return (int32_t)(s->start_hold_ms / 100);
    case SET_TARE_ON_START:
        return s->tare_on_start;
    case SET_AUTO_STOP:
        return s->auto_stop;
    case SET_STOP_BAR:
        return (int32_t)lroundf(s->stop_bar * 10);
    case SET_STOP_HOLD:
        return (int32_t)(s->stop_hold_ms / 100);
    }
    return 0;
}

static void setting_set(brew_settings_t *s, setting_id_t id, int32_t v)
{
    switch (id) {
    case SET_AUTO_START:
        s->auto_start = v != 0;
        break;
    case SET_START_BAR:
        s->start_bar = v / 10.0f;
        break;
    case SET_START_HOLD:
        s->start_hold_ms = (uint32_t)v * 100;
        break;
    case SET_TARE_ON_START:
        s->tare_on_start = v != 0;
        break;
    case SET_AUTO_STOP:
        s->auto_stop = v != 0;
        break;
    case SET_STOP_BAR:
        s->stop_bar = v / 10.0f;
        break;
    case SET_STOP_HOLD:
        s->stop_hold_ms = (uint32_t)v * 100;
        break;
    }
}

static void format_setting(char *buf, size_t cap, setting_id_t id, int32_t v)
{
    switch (id) {
    case SET_START_BAR:
    case SET_STOP_BAR:
        snprintf(buf, cap, "%.1f bar", v / 10.0);
        break;
    case SET_START_HOLD:
    case SET_STOP_HOLD:
        snprintf(buf, cap, "%.1f s", v / 10.0);
        break;
    default:
        buf[0] = '\0';
        break;
    }
}

static void sync_settings_controls(void)
{
    char buf[24];
    for (size_t i = 0; i < sizeof s_rows / sizeof s_rows[0]; i++) {
        setting_row_t *row = &s_rows[i];
        int32_t v = setting_get(&s_ui.settings, row->id);
        if (row->is_switch) {
            lv_obj_set_state(row->control, LV_STATE_CHECKED, v != 0);
        } else {
            lv_slider_set_value(row->control, v, LV_ANIM_OFF);
            format_setting(buf, sizeof buf, row->id, v);
            lv_label_set_text(row->value_label, buf);
        }
    }
    sync_display_controls();
}

static void on_setting_changed(lv_event_t *e)
{
    setting_row_t *row = lv_event_get_user_data(e);
    int32_t v = row->is_switch ? lv_obj_has_state(row->control, LV_STATE_CHECKED)
                               : lv_slider_get_value(row->control);
    setting_set(&s_ui.settings, row->id, v);
    app_update_brew_settings(&s_ui.settings);
    if (!row->is_switch) {
        char buf[24];
        format_setting(buf, sizeof buf, row->id, v);
        lv_label_set_text(row->value_label, buf);
    }
}

static void show_brightness(int32_t pct)
{
    char buf[8];
    snprintf(buf, sizeof buf, "%d%%", (int)pct);
    lv_label_set_text(s_ui.brightness_value, buf);
}

static void on_brightness_changed(lv_event_t *e)
{
    int32_t pct = lv_slider_get_value(s_ui.brightness_slider) * 10;
    display_set_brightness((uint8_t)pct);
    show_brightness(pct);
}

static void on_brightness_released(lv_event_t *e)
{
    display_save();
}

static void show_rotation(int32_t quarter_turns)
{
    char buf[16];
    snprintf(buf, sizeof buf, "%d degrees", (int)quarter_turns * 90);
    lv_label_set_text(s_ui.rotation_value, buf);
}

static void on_rotation_changed(lv_event_t *e)
{
    show_rotation(lv_slider_get_value(s_ui.rotation_slider));
}

/* Rotates only on release: turning the screen mid-drag would move the slider out from under the finger. */
static void on_rotation_released(lv_event_t *e)
{
    int32_t quarter_turns = lv_slider_get_value(s_ui.rotation_slider);
    if (quarter_turns != display_rotation()) {
        display_set_rotation((uint8_t)quarter_turns);
        display_save();
    }
}

static void sync_display_controls(void)
{
    lv_slider_set_value(s_ui.brightness_slider, display_brightness_pct() / 10, LV_ANIM_OFF);
    show_brightness(display_brightness_pct());
    int32_t offset_tenths = (int32_t)lroundf(app_pressure_offset() * 10);
    lv_slider_set_value(s_ui.offset_slider, offset_tenths, LV_ANIM_OFF);
    show_offset(offset_tenths);
    lv_slider_set_value(s_ui.tz_slider, rtc_utc_offset_min() / 15, LV_ANIM_OFF);
    show_time_zone(rtc_utc_offset_min() / 15);
    lv_slider_set_value(s_ui.rotation_slider, display_rotation(), LV_ANIM_OFF);
    show_rotation(display_rotation());
}

static lv_obj_t *make_settings_box(lv_obj_t *parent, int32_t height)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_set_size(box, LV_PCT(100), height);
    lv_obj_set_style_bg_color(box, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    return box;
}

static void on_set_wifi(lv_event_t *e)
{
    ui_wifi_open();
}

/* The time zone slider moves in quarter hours. */
static void show_time_zone(int32_t quarters)
{
    char buf[16];
    tz_describe((int)quarters * 15, buf, sizeof buf);
    lv_label_set_text(s_ui.tz_value, buf);
}

static void on_tz_changed(lv_event_t *e)
{
    show_time_zone(lv_slider_get_value(s_ui.tz_slider));
}

static void on_tz_released(lv_event_t *e)
{
    rtc_set_utc_offset_min((int)lv_slider_get_value(s_ui.tz_slider) * 15);
}

/* Pressure offset, in tenths of a bar on the slider. */
static void show_offset(int32_t tenths)
{
    char buf[16];
    snprintf(buf, sizeof buf, "%+.1f bar", tenths / 10.0);
    lv_label_set_text(s_ui.offset_value, buf);
}

static void on_offset_changed(lv_event_t *e)
{
    show_offset(lv_slider_get_value(s_ui.offset_slider));
}

static void on_offset_released(lv_event_t *e)
{
    app_set_pressure_offset(lv_slider_get_value(s_ui.offset_slider) / 10.0f);
}

static void build_offset_setting(lv_obj_t *overlay)
{
    lv_obj_t *box = make_settings_box(overlay, 84);
    lv_obj_t *title = make_label(box, &lv_font_montserrat_16, COLOR_TEXT, "Pressure offset");
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);
    s_ui.offset_value = make_label(box, &lv_font_montserrat_16, COLOR_WEIGHT, "");
    lv_obj_align(s_ui.offset_value, LV_ALIGN_TOP_RIGHT, 0, 0);
    s_ui.offset_slider = lv_slider_create(box);
    int32_t max_tenths = (int32_t)lroundf(BREW_PRESSURE_OFFSET_MAX_BAR * 10);
    lv_slider_set_range(s_ui.offset_slider, -max_tenths, max_tenths);
    lv_obj_set_width(s_ui.offset_slider, LV_PCT(94));
    lv_obj_align(s_ui.offset_slider, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_add_event_cb(s_ui.offset_slider, on_offset_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_ui.offset_slider, on_offset_released, LV_EVENT_RELEASED, NULL);
}

static void build_time_settings(lv_obj_t *overlay)
{
    lv_obj_t *box = make_settings_box(overlay, 72);
    lv_obj_t *title = make_label(box, &lv_font_montserrat_16, COLOR_TEXT, "Wi-Fi (sets the clock)");
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);
    s_ui.wifi_value = make_label(box, &lv_font_montserrat_16, COLOR_WEIGHT, "");
    lv_obj_set_width(s_ui.wifi_value, 300);
    lv_label_set_long_mode(s_ui.wifi_value, LV_LABEL_LONG_DOT);
    lv_obj_align(s_ui.wifi_value, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_t *set_wifi = make_button(box, 100, 48, "Set", on_set_wifi, NULL, NULL);
    lv_obj_align(set_wifi, LV_ALIGN_RIGHT_MID, 0, 0);

    box = make_settings_box(overlay, 84);
    title = make_label(box, &lv_font_montserrat_16, COLOR_TEXT, "Time zone");
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);
    s_ui.tz_value = make_label(box, &lv_font_montserrat_16, COLOR_WEIGHT, "");
    lv_obj_align(s_ui.tz_value, LV_ALIGN_TOP_RIGHT, 0, 0);
    s_ui.tz_slider = lv_slider_create(box);
    lv_slider_set_range(s_ui.tz_slider, TZ_MIN_OFFSET_MIN / 15, TZ_MAX_OFFSET_MIN / 15);
    lv_obj_set_width(s_ui.tz_slider, LV_PCT(94));
    lv_obj_align(s_ui.tz_slider, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_add_event_cb(s_ui.tz_slider, on_tz_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_ui.tz_slider, on_tz_released, LV_EVENT_RELEASED, NULL);
}

static void build_display_settings(lv_obj_t *overlay)
{
    lv_obj_t *box = make_settings_box(overlay, 84);
    lv_obj_t *title = make_label(box, &lv_font_montserrat_16, COLOR_TEXT, "Screen brightness");
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);
    s_ui.brightness_value = make_label(box, &lv_font_montserrat_16, COLOR_WEIGHT, "");
    lv_obj_align(s_ui.brightness_value, LV_ALIGN_TOP_RIGHT, 0, 0);
    s_ui.brightness_slider = lv_slider_create(box);
    lv_slider_set_range(s_ui.brightness_slider, DISPLAY_MIN_BRIGHTNESS_PCT / 10, 10);
    lv_obj_set_width(s_ui.brightness_slider, LV_PCT(94));
    lv_obj_align(s_ui.brightness_slider, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_add_event_cb(s_ui.brightness_slider, on_brightness_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_ui.brightness_slider, on_brightness_released, LV_EVENT_RELEASED, NULL);

    box = make_settings_box(overlay, 84);
    title = make_label(box, &lv_font_montserrat_16, COLOR_TEXT, "Screen rotation");
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);
    s_ui.rotation_value = make_label(box, &lv_font_montserrat_16, COLOR_WEIGHT, "");
    lv_obj_align(s_ui.rotation_value, LV_ALIGN_TOP_RIGHT, 0, 0);
    s_ui.rotation_slider = lv_slider_create(box);
    lv_slider_set_range(s_ui.rotation_slider, 0, 3);
    lv_obj_set_width(s_ui.rotation_slider, LV_PCT(94));
    lv_obj_align(s_ui.rotation_slider, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_add_event_cb(s_ui.rotation_slider, on_rotation_changed, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_ui.rotation_slider, on_rotation_released, LV_EVENT_RELEASED, NULL);
}

static void build_settings_panel(lv_obj_t *scr)
{
    lv_obj_t *overlay = make_overlay(scr, "Settings", on_close_settings);
    for (size_t i = 0; i < sizeof s_rows / sizeof s_rows[0]; i++) {
        setting_row_t *row = &s_rows[i];
        lv_obj_t *box = lv_obj_create(overlay);
        lv_obj_set_size(box, LV_PCT(100), row->is_switch ? 60 : 84);
        lv_obj_set_style_bg_color(box, lv_color_hex(COLOR_PANEL), 0);
        lv_obj_set_style_border_width(box, 0, 0);
        lv_obj_set_style_radius(box, 12, 0);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *title = make_label(box, &lv_font_montserrat_16, COLOR_TEXT, row->title);
        lv_obj_align(title, row->is_switch ? LV_ALIGN_LEFT_MID : LV_ALIGN_TOP_LEFT, 0, 0);

        if (row->is_switch) {
            row->control = lv_switch_create(box);
            lv_obj_set_size(row->control, 64, 34);
            lv_obj_align(row->control, LV_ALIGN_RIGHT_MID, 0, 0);
        } else {
            row->value_label = make_label(box, &lv_font_montserrat_16, COLOR_WEIGHT, "");
            lv_obj_align(row->value_label, LV_ALIGN_TOP_RIGHT, 0, 0);
            row->control = lv_slider_create(box);
            lv_slider_set_range(row->control, row->min, row->max);
            lv_obj_set_width(row->control, LV_PCT(94));
            lv_obj_align(row->control, LV_ALIGN_BOTTOM_MID, 0, -6);
        }
        lv_obj_add_event_cb(row->control, on_setting_changed, LV_EVENT_VALUE_CHANGED, row);
    }

    build_offset_setting(overlay);

    lv_obj_t *clock_box = lv_obj_create(overlay);
    lv_obj_set_size(clock_box, LV_PCT(100), 72);
    lv_obj_set_style_bg_color(clock_box, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_border_width(clock_box, 0, 0);
    lv_obj_set_style_radius(clock_box, 12, 0);
    lv_obj_clear_flag(clock_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *clock_title = make_label(clock_box, &lv_font_montserrat_16, COLOR_TEXT, "Clock");
    lv_obj_align(clock_title, LV_ALIGN_TOP_LEFT, 0, 0);
    s_ui.clock_value = make_label(clock_box, &lv_font_montserrat_16, COLOR_WEIGHT, "");
    lv_obj_align(s_ui.clock_value, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_t *set_clock = make_button(clock_box, 100, 48, "Set", on_set_clock, NULL, NULL);
    lv_obj_align(set_clock, LV_ALIGN_RIGHT_MID, 0, 0);

    build_time_settings(overlay);
    build_display_settings(overlay);
    s_ui.settings_panel = overlay;
}

/* Brew setup: the quick choices for the next brew */

static void on_close_setup(lv_event_t *e)
{
    lv_obj_add_flag(s_ui.setup_panel, LV_OBJ_FLAG_HIDDEN);
}

/* For starting over after a wrong setup. Closes the page so the cleared screen shows. */
static void on_reset(lv_event_t *e)
{
    app_reset();
    on_close_setup(e);
}

static void on_pick_scale(lv_event_t *e)
{
    app_select_brew_scale((device_id_t)(intptr_t)lv_event_get_user_data(e));
}

static void on_pick_mode(lv_event_t *e)
{
    app_set_mode((brew_mode_t)(intptr_t)lv_event_get_user_data(e));
}

static void style_choice(lv_obj_t *button, bool chosen, bool available)
{
    lv_obj_set_style_bg_color(button, lv_color_hex(chosen ? COLOR_WEIGHT : COLOR_BUTTON), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(button, 0), lv_color_hex(chosen ? COLOR_BG : COLOR_TEXT), 0);
    set_available(button, available);
}

static void refresh_setup(const app_view_t *v)
{
    const brew_t *b = &v->brew;
    for (int d = 0; d < DEV_COUNT; d++) {
        if (s_ui.setup_scale_button[d]) {
            /* Only a connected scale can be picked; the chosen one stays lit even while it is away. */
            style_choice(s_ui.setup_scale_button[d], d == (int)b->brew_scale,
                         b->connected[d] || d == (int)b->brew_scale);
        }
    }
    if (b->has_dose) {
        char buf[16];
        snprintf(buf, sizeof buf, "%.1f g", b->dose_g);
        lv_label_set_text(s_ui.setup_dose_label, buf);
    } else {
        lv_label_set_text(s_ui.setup_dose_label, "--");
    }
    set_available(s_ui.setup_from_scale, b->connected[brew_dose_source(b)]);
    for (int m = 0; m < BREW_MODE_COUNT; m++) {
        style_choice(s_ui.setup_mode_button[m], (int)b->mode == m, true);
    }
}

static lv_obj_t *make_choice_row(lv_obj_t *overlay, const char *title)
{
    lv_obj_t *caption = make_label(overlay, &lv_font_montserrat_20, COLOR_MUTED, title);
    (void)caption;
    lv_obj_t *row = lv_obj_create(overlay);
    lv_obj_set_size(row, LV_PCT(100), 72);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_style_pad_column(row, 10, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

/* Tapping steps once; holding repeats, and speeds up after the first gram. */
static void on_dose_step(lv_event_t *e)
{
    int direction = (int)(intptr_t)lv_event_get_user_data(e);
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        s_ui.dose_repeats = 0;
        return;
    }
    if (code == LV_EVENT_CLICKED && s_ui.dose_repeats > 0) {
        return; /* the end of a hold, not a tap */
    }
    if (code == LV_EVENT_LONG_PRESSED_REPEAT) {
        s_ui.dose_repeats++;
    }
    brew_t *b = &s_ui.view.brew;
    int32_t dg = b->mode == BREW_MODE_ESPRESSO ? DOSE_ESPRESSO_DG : DOSE_FILTER_DG;
    if (b->has_dose) {
        dg = (int32_t)lroundf(b->dose_g * 10) + direction * (s_ui.dose_repeats > DOSE_FAST_AFTER ? 5 : 1);
    }
    dg = LV_CLAMP(1, dg, DOSE_MAX_DG);
    app_set_dose(true, dg / 10.0f);
    /* Shown and stepped from at once, ahead of the next refresh. */
    brew_set_dose(b, true, dg / 10.0f);
    refresh_setup(&s_ui.view);
}

static void make_dose_step(lv_obj_t *row, const char *symbol, int direction)
{
    void *arg = (void *)(intptr_t)direction;
    lv_obj_t *button = make_button(row, 76, 68, symbol, on_dose_step, arg, NULL);
    lv_obj_add_event_cb(button, on_dose_step, LV_EVENT_PRESSED, arg);
    lv_obj_add_event_cb(button, on_dose_step, LV_EVENT_LONG_PRESSED_REPEAT, arg);
}

static void build_setup_panel(lv_obj_t *scr)
{
    lv_obj_t *overlay = make_overlay(scr, "Brew setup", on_close_setup);
    lv_obj_t *reset = make_button(lv_obj_get_child(overlay, 0), 100, 48, "Reset", on_reset, NULL, NULL);
    lv_obj_align(reset, LV_ALIGN_RIGHT_MID, -110, 0);
    lv_obj_t *row = make_choice_row(overlay, "Mode");
    for (int m = 0; m < BREW_MODE_COUNT; m++) {
        s_ui.setup_mode_button[m] =
            make_button(row, 145, 68, brew_mode_name((uint8_t)m), on_pick_mode, (void *)(intptr_t)m, NULL);
    }
    row = make_choice_row(overlay, "Scale");
    for (int d = 0; d < DEV_COUNT; d++) {
        if (!device_desc(d)->is_scale) {
            continue;
        }
        s_ui.setup_scale_button[d] =
            make_button(row, 223, 68, device_desc(d)->label, on_pick_scale, (void *)(intptr_t)d, NULL);
    }
    row = make_choice_row(overlay, "Dose");
    make_dose_step(row, LV_SYMBOL_MINUS, -1);
    make_button(row, 124, 68, "--", on_open_dose, NULL, &s_ui.setup_dose_label);
    make_dose_step(row, LV_SYMBOL_PLUS, 1);
    s_ui.setup_from_scale = make_button(row, 150, 68, "Use scale", on_dose, NULL, NULL);
    s_ui.setup_panel = overlay;
}

/* Dose entry */

static void fill_dose_field(bool has, float grams)
{
    char buf[16] = "";
    if (has) {
        snprintf(buf, sizeof buf, "%.1f", grams);
    }
    lv_textarea_set_text(s_ui.dose_field, buf);
}

static void apply_dose(void)
{
    const char *text = lv_textarea_get_text(s_ui.dose_field);
    char *end = NULL;
    float grams = strtof(text, &end);
    bool has = end != text && grams > 0;
    app_set_dose(has, has ? grams : 0);
}

static void on_open_dose(lv_event_t *e)
{
    const brew_t *b = &s_ui.view.brew;
    fill_dose_field(b->has_dose, b->dose_g);
    lv_obj_add_state(s_ui.dose_field, LV_STATE_FOCUSED);
    /* Once a shot has run, the brew scale holds the cup, not the dose. */
    device_id_t source = brew_dose_source(b);
    set_available(s_ui.dose_from_scale, b->connected[source] && !(brew_busy(b) && source == b->brew_scale));
    lv_obj_remove_flag(s_ui.dose_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ui.dose_panel);
}

static void on_close_dose(lv_event_t *e)
{
    apply_dose();
    lv_obj_add_flag(s_ui.dose_panel, LV_OBJ_FLAG_HIDDEN);
}

static void on_dose_from_scale(lv_event_t *e)
{
    const brew_t *b = &s_ui.view.brew;
    device_id_t source = brew_dose_source(b);
    if (b->connected[source]) {
        fill_dose_field(true, b->weight_g[source]);
    }
}

static void on_keyboard_ready(lv_event_t *e)
{
    on_close_dose(e);
}

static void build_dose_panel(lv_obj_t *scr)
{
    lv_obj_t *overlay = make_overlay(scr, "Dose", on_close_dose);
    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *row = lv_obj_create(overlay);
    lv_obj_set_size(row, LV_PCT(100), 64);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = make_label(row, &lv_font_montserrat_20, COLOR_TEXT, "Dose, g");
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);

    lv_obj_t *field = lv_textarea_create(row);
    lv_obj_set_size(field, 130, 56);
    lv_obj_align(field, LV_ALIGN_LEFT_MID, 100, 0);
    lv_textarea_set_one_line(field, true);
    lv_textarea_set_accepted_chars(field, "0123456789.");
    lv_textarea_set_max_length(field, 5);
    lv_textarea_set_placeholder_text(field, "--");
    lv_obj_set_style_text_font(field, &lv_font_montserrat_20, 0);
    lv_obj_set_style_bg_color(field, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_text_color(field, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_border_color(field, lv_color_hex(COLOR_WEIGHT), LV_STATE_FOCUSED);
    s_ui.dose_field = field;

    lv_obj_t *from_scale = make_button(row, 180, 56, "From scale", on_dose_from_scale, NULL, NULL);
    lv_obj_align(from_scale, LV_ALIGN_RIGHT_MID, 0, 0);
    s_ui.dose_from_scale = from_scale;

    lv_obj_t *keyboard = lv_keyboard_create(overlay);
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_NUMBER);
    lv_obj_set_size(keyboard, LV_PCT(100), 220);
    lv_obj_set_style_text_font(keyboard, &lv_font_montserrat_20, LV_PART_ITEMS);
    lv_keyboard_set_textarea(keyboard, field);
    lv_obj_add_event_cb(keyboard, on_keyboard_ready, LV_EVENT_READY, NULL);
    s_ui.keyboard = keyboard;
    s_ui.dose_panel = overlay;
}

/* Refresh */

static void reset_chart(void)
{
    lv_chart_set_all_values(s_ui.chart, s_ui.pressure_series, LV_CHART_POINT_NONE);
    lv_chart_set_all_values(s_ui.chart, s_ui.weight_series, LV_CHART_POINT_NONE);
    s_ui.weight_axis_g = WEIGHT_MIN_AXIS_G;
    lv_chart_set_axis_range(s_ui.chart, LV_CHART_AXIS_SECONDARY_Y, 0, WEIGHT_MIN_AXIS_G * 10);
    lv_label_set_text(s_ui.weight_axis_label, "60 g");
    s_ui.last_sample = -1;
}

static void record_samples(const app_view_t *v)
{
    const brew_t *b = &v->brew;
    if (b->shot_id != s_ui.chart_shot_id) {
        s_ui.chart_shot_id = b->shot_id;
        reset_chart();
    }
    if (b->shot != SHOT_RUNNING) {
        return;
    }
    int32_t index = (int32_t)(brew_elapsed_ms(b, v->now_ms) / SAMPLE_MS);
    if (index >= CHART_POINTS) {
        return;
    }
    float weight = b->weight_g[b->brew_scale];
    /* The orange line is pressure for espresso and flow for filter, both on a 0 to 12 scale. */
    float line = b->mode == BREW_MODE_FILTER ? brew_flow_g_s(b, v->now_ms) : b->pressure_bar;
    int32_t pressure_point = b->mode == BREW_MODE_RATIO ? LV_CHART_POINT_NONE : (int32_t)lroundf(line * 10);
    int32_t weight_point = b->connected[b->brew_scale] ? (int32_t)lroundf(weight * 10) : LV_CHART_POINT_NONE;
    for (int32_t i = s_ui.last_sample + 1; i <= index; i++) {
        lv_chart_set_series_value_by_id(s_ui.chart, s_ui.pressure_series, i, pressure_point);
        lv_chart_set_series_value_by_id(s_ui.chart, s_ui.weight_series, i, weight_point);
    }
    s_ui.last_sample = index;

    if (weight > s_ui.weight_axis_g) {
        s_ui.weight_axis_g = ((int32_t)weight / 20 + 1) * 20;
        lv_chart_set_axis_range(s_ui.chart, LV_CHART_AXIS_SECONDARY_Y, 0, s_ui.weight_axis_g * 10);
        lv_label_set_text_fmt(s_ui.weight_axis_label, "%d g", (int)s_ui.weight_axis_g);
    }
    lv_chart_refresh(s_ui.chart);
}

static void refresh_main(const app_view_t *v)
{
    const brew_t *b = &v->brew;
    char buf[48];

    int wanted = 0;
    int ready = 0;
    for (int d = 0; d < DEV_COUNT; d++) {
        wanted += v->link[d] != LINK_OFF;
        ready += v->link[d] == LINK_READY;
    }
    uint32_t ble_color = wanted == 0 ? COLOR_OFF : ready == wanted ? COLOR_READY : COLOR_BUSY;
    if (wanted == 0) {
        snprintf(buf, sizeof buf, LV_SYMBOL_BLUETOOTH);
    } else {
        snprintf(buf, sizeof buf, LV_SYMBOL_BLUETOOTH " %d/%d", ready, wanted);
    }
    lv_label_set_text(s_ui.ble_label, buf);
    lv_obj_set_style_text_color(s_ui.ble_label, lv_color_hex(ble_color), 0);

    bool running = b->shot == SHOT_RUNNING;
    bool ready_to_start = b->shot == SHOT_READY;
    bool busy = brew_busy(b);
    for (int i = 0; i < s_ui.shot_locked_count; i++) {
        set_available(s_ui.shot_locked[i], !busy);
    }
    /* The timer stays readable but cannot open anything over the graph mid-shot. */
    if (busy) {
        lv_obj_remove_flag(s_ui.timer_label, LV_OBJ_FLAG_CLICKABLE);
        ui_splash_close(); /* Ready can be tapped just before it opens */
    } else {
        lv_obj_add_flag(s_ui.timer_label, LV_OBJ_FLAG_CLICKABLE);
    }

    snprintf(buf, sizeof buf, "%.1f s", brew_elapsed_ms(b, v->now_ms) / 1000.0);
    bool saved = !busy && s_ui.saved_note && lv_tick_elaps(s_ui.saved_at) < SAVED_NOTE_MS;
    s_ui.saved_note = saved;
    lv_label_set_text(s_ui.timer_label, ready_to_start ? "Ready" : saved ? "Saved" : buf);
    uint32_t timer_color = ready_to_start ? COLOR_BUSY : saved ? COLOR_READY : COLOR_TEXT;
    lv_obj_set_style_text_color(s_ui.timer_label, lv_color_hex(timer_color), 0);

    if (b->mode != s_ui.shown_mode) {
        layout_for_mode(b->mode);
    }
    /* The scale is teal when connected, grey if not. */
    bool filter = b->mode == BREW_MODE_FILTER;
    lv_label_set_text(s_ui.mode_label, brew_mode_short_name((uint8_t)b->mode));
    lv_label_set_text(s_ui.scale_label, device_desc(b->brew_scale)->short_label);
    lv_obj_set_style_text_color(s_ui.scale_label,
                                lv_color_hex(b->connected[b->brew_scale] ? COLOR_WEIGHT : COLOR_MUTED), 0);

    lv_label_set_text(s_ui.pressure_caption, filter ? "Flow, g/s" : "Pressure, bar");
    lv_label_set_text(s_ui.line_axis_label, filter ? "12 g/s" : "12 bar");
    bool line_known = filter ? b->connected[b->brew_scale] : b->connected[DEV_BOOKOO];
    if (line_known) {
        snprintf(buf, sizeof buf, "%.1f", filter ? brew_flow_g_s(b, v->now_ms) : b->pressure_bar);
        lv_label_set_text(s_ui.pressure_value, buf);
    } else {
        lv_label_set_text(s_ui.pressure_value, "--");
    }

    bool output_known = brew_output_known(b);
    if (output_known) {
        snprintf(buf, sizeof buf, "%.1f", brew_output_g(b));
        lv_label_set_text(s_ui.weight_value, buf);
    } else {
        lv_label_set_text(s_ui.weight_value, "--");
    }
    lv_label_set_text(s_ui.weight_caption, b->has_brew ? "Output, g" : "Weight, g");

    float ratio;
    if (brew_ratio(b, &ratio)) {
        snprintf(buf, sizeof buf, "1:%.1f", ratio);
        lv_label_set_text(s_ui.ratio_value, buf);
    } else {
        lv_label_set_text(s_ui.ratio_value, "--");
    }
    char out[16] = "--";
    if (output_known) {
        snprintf(out, sizeof out, "%.1f g", brew_output_g(b));
    }
    float dose;
    if (brew_dose_g(b, &dose)) {
        snprintf(buf, sizeof buf, "Dose %.1f g\nOut %s", dose, out);
    } else {
        snprintf(buf, sizeof buf, "Out %s", out);
    }
    lv_label_set_text(s_ui.ratio_detail, buf);

    bool paused = b->shot == SHOT_PAUSED;
    row_t row = ready_to_start ? ROW_READY : running ? ROW_RUNNING : paused ? ROW_PAUSED : ROW_IDLE;
    if (row != s_ui.row) {
        s_ui.row = row;
        s_ui.row_since = lv_tick_get();
    }
    for (int i = 0; i < 5; i++) {
        show_if(s_ui.idle_row[i], !busy);
    }
    /* Start when it would begin at once, Ready when it would wait for pressure or a pour. */
    bool starts_at_once =
        brew_wait(b) == BREW_WAIT_NONE && (brew_can_start(b) || b->mode == BREW_MODE_RATIO);
    lv_label_set_text(s_ui.start_label, starts_at_once ? "Start" : "Ready");
    set_available(s_ui.start_button, brew_can_start(b));
    set_available(s_ui.dose_button, b->connected[brew_dose_source(b)]);
    set_available(s_ui.tare_button, b->connected[b->brew_scale]);
    show_if(s_ui.cancel_button, ready_to_start);
    if (ready_to_start) {
        const char *hint = b->ready_wait == BREW_WAIT_WEIGHT ? "Starts when you pour"
                           : b->connected[DEV_BOOKOO]        ? "Starts when pressure rises"
                                                             : "Waiting for the Bookoo to reconnect";
        lv_label_set_text(s_ui.cancel_hint, hint);
    }
    show_if(s_ui.stop_button, running);
    show_if(s_ui.stopped_dose_button, paused && b->mode != BREW_MODE_RATIO);
    lv_label_set_text(s_ui.finish_label, will_be_saved(v) ? "Save" : "Reset");
    show_if(s_ui.resume_button, paused);
    show_if(s_ui.finish_button, paused);
}

#define FOUND_RECENTLY_MS 30000

static const char *signal_text(int rssi)
{
    if (rssi > -65) {
        return "strong";
    }
    return rssi > -80 ? "fair" : "weak";
}

static void refresh_devices(const app_view_t *v)
{
    char buf[64];
    lv_label_set_text(s_ui.scan_label, v->discovering ? "Scanning" : "Scan");
    lv_obj_set_state(s_ui.scan_button, LV_STATE_DISABLED, v->discovering);

    for (int d = 0; d < DEV_COUNT; d++) {
        link_state_t state = v->link[d];
        int battery = v->brew.battery_pct[d];
        bool found = v->seen_ms[d] > 0 && v->now_ms - v->seen_ms[d] < FOUND_RECENTLY_MS;
        uint32_t color = link_color(state);
        if (state == LINK_READY && battery >= 0) {
            snprintf(buf, sizeof buf, "%s\nBattery %d%%", link_text(state), battery);
        } else if (state != LINK_OFF) {
            snprintf(buf, sizeof buf, "%s", link_text(state));
        } else if (found) {
            snprintf(buf, sizeof buf, "Found nearby\nSignal %s", signal_text(v->rssi[d]));
            color = COLOR_WEIGHT;
        } else {
            snprintf(buf, sizeof buf, "Not found. Wake it, then tap Scan");
            color = COLOR_MUTED;
        }
        lv_label_set_text(s_ui.device_status[d], buf);
        lv_obj_set_style_text_color(s_ui.device_status[d], lv_color_hex(color), 0);

        bool usable = state != LINK_OFF || found;
        lv_obj_set_style_opa(s_ui.device_row[d], usable ? LV_OPA_COVER : LV_OPA_50, 0);
        lv_obj_set_state(s_ui.device_toggle[d], LV_STATE_DISABLED, !usable);
        lv_label_set_text(s_ui.device_button_label[d], state == LINK_OFF ? "Connect" : "Disconnect");
        if (v->has_addr[d]) {
            lv_obj_remove_flag(s_ui.device_forget[d], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_ui.device_forget[d], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void on_refresh(lv_timer_t *timer)
{
    app_tick(&s_ui.view);
    record_samples(&s_ui.view);
    refresh_main(&s_ui.view);
    if (!lv_obj_has_flag(s_ui.devices_panel, LV_OBJ_FLAG_HIDDEN)) {
        refresh_devices(&s_ui.view);
    }
    if (!lv_obj_has_flag(s_ui.setup_panel, LV_OBJ_FLAG_HIDDEN)) {
        refresh_setup(&s_ui.view);
    }
    if (!lv_obj_has_flag(s_ui.settings_panel, LV_OBJ_FLAG_HIDDEN)) {
        char buf[32];
        ui_clock_describe_now(buf, sizeof buf);
        lv_label_set_text(s_ui.clock_value, buf);
        char wifi[64];
        ui_wifi_describe(wifi, sizeof wifi);
        if (strcmp(lv_label_get_text(s_ui.wifi_value), wifi) != 0) {
            lv_label_set_text(s_ui.wifi_value, wifi);
        }
    }
    ui_clock_refresh(&s_ui.view);
    ui_wifi_refresh();
}

void ui_start(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(COLOR_BG), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    build_top_bar(scr);
    build_readouts(scr);
    build_chart(scr);
    build_actions(scr);
    layout_for_mode(BREW_MODE_ESPRESSO);
    build_devices_panel(scr);
    build_settings_panel(scr);
    build_dose_panel(scr);
    build_setup_panel(scr);
    ui_history_build(scr);
    ui_wifi_build(scr);
    ui_clock_build(scr);
    ui_splash_show();

    app_tick(&s_ui.view);
    s_ui.chart_shot_id = s_ui.view.brew.shot_id;
    s_ui.settings = s_ui.view.brew.cfg;
    lv_timer_create(on_refresh, REFRESH_MS, NULL);
}
