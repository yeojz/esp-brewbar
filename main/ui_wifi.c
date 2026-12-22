#include "ui_wifi.h"

#include <stdio.h>
#include <string.h>

#include "net.h"
#include "ui_widgets.h"

static struct {
    net_status_t status;

    lv_obj_t *picker;
    lv_obj_t *scan_label;
    lv_obj_t *state_label;
    lv_obj_t *forget_button;
    lv_obj_t *rows[NET_SCAN_MAX];
    lv_obj_t *row_name[NET_SCAN_MAX];
    lv_obj_t *row_detail[NET_SCAN_MAX];
    lv_obj_t *empty_label;

    lv_obj_t *password_panel;
    lv_obj_t *password_title;
    lv_obj_t *password_field;
    lv_obj_t *show_label;
    char joining[NET_SSID_MAX];
} s_wifi;

static void set_text_if_changed(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

static const char *signal_word(int8_t rssi)
{
    if (rssi >= -60) {
        return "strong";
    }
    return rssi >= -75 ? "fair" : "weak";
}

void ui_wifi_describe(char *buf, size_t cap)
{
    net_status_t s;
    net_status(&s);
    switch (s.state) {
    case NET_NOT_SET_UP:
        snprintf(buf, cap, "Not set up");
        break;
    case NET_CONNECTING:
        snprintf(buf, cap, "Connecting to %s", s.ssid);
        break;
    case NET_CONNECTED:
        snprintf(buf, cap, "%s, %s", s.ssid, s.ip);
        break;
    case NET_WRONG_PASSWORD:
        snprintf(buf, cap, "%s: wrong password?", s.ssid);
        break;
    case NET_NOT_FOUND:
        snprintf(buf, cap, "%s not found", s.ssid);
        break;
    }
}

/* Password entry */

static void close_password(void)
{
    lv_obj_add_flag(s_wifi.password_panel, LV_OBJ_FLAG_HIDDEN);
}

static void on_password_cancel(lv_event_t *e)
{
    close_password();
}

static void on_join(lv_event_t *e)
{
    net_connect(s_wifi.joining, lv_textarea_get_text(s_wifi.password_field));
    lv_textarea_set_text(s_wifi.password_field, "");
    close_password();
}

static void on_show_password(lv_event_t *e)
{
    bool hidden = lv_textarea_get_password_mode(s_wifi.password_field);
    lv_textarea_set_password_mode(s_wifi.password_field, !hidden);
    lv_label_set_text(s_wifi.show_label, hidden ? "Hide" : "Show");
}

static void open_password(const char *ssid)
{
    strlcpy(s_wifi.joining, ssid, sizeof s_wifi.joining);
    lv_label_set_text_fmt(s_wifi.password_title, "%s", ssid);
    lv_textarea_set_text(s_wifi.password_field, "");
    lv_textarea_set_password_mode(s_wifi.password_field, true);
    lv_label_set_text(s_wifi.show_label, "Show");
    lv_obj_remove_flag(s_wifi.password_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_wifi.password_panel);
}

static void build_password(lv_obj_t *scr)
{
    lv_obj_t *overlay = make_overlay(scr, "", on_password_cancel);
    lv_obj_set_style_pad_row(overlay, 6, 0);
    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *header = lv_obj_get_child(overlay, 0);
    s_wifi.password_title = lv_obj_get_child(header, 0);
    lv_obj_set_style_text_font(s_wifi.password_title, &lv_font_montserrat_20, 0);
    lv_obj_set_width(s_wifi.password_title, 220);
    lv_label_set_long_mode(s_wifi.password_title, LV_LABEL_LONG_DOT);
    lv_obj_t *cancel = lv_obj_get_child(header, 1);
    lv_label_set_text(lv_obj_get_child(cancel, 0), "Cancel");
    lv_obj_t *join = make_button(header, 100, 48, "Join", on_join, NULL, NULL);
    lv_obj_set_style_bg_color(join, lv_color_hex(COLOR_START), 0);
    lv_obj_align(join, LV_ALIGN_RIGHT_MID, -110, 0);

    lv_obj_t *row = lv_obj_create(overlay);
    lv_obj_set_size(row, LV_PCT(100), 56);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *field = lv_textarea_create(row);
    lv_obj_set_size(field, 350, 52);
    lv_obj_align(field, LV_ALIGN_LEFT_MID, 0, 0);
    lv_textarea_set_one_line(field, true);
    lv_textarea_set_max_length(field, NET_PASSWORD_MAX - 1);
    lv_textarea_set_placeholder_text(field, "Password (empty for an open network)");
    lv_obj_set_style_text_font(field, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_font(field, &lv_font_montserrat_16, LV_PART_TEXTAREA_PLACEHOLDER);
    s_wifi.password_field = field;
    lv_obj_t *show = make_button(row, 90, 52, "Show", on_show_password, NULL, &s_wifi.show_label);
    lv_obj_align(show, LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_t *keyboard = lv_keyboard_create(overlay);
    lv_obj_set_size(keyboard, LV_PCT(100), 320);
    lv_keyboard_set_textarea(keyboard, field);
    lv_obj_add_event_cb(keyboard, on_join, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(keyboard, on_password_cancel, LV_EVENT_CANCEL, NULL);

    s_wifi.password_panel = overlay;
}

/* Network picker */

static void on_close_picker(lv_event_t *e)
{
    lv_obj_add_flag(s_wifi.picker, LV_OBJ_FLAG_HIDDEN);
}

static void on_scan(lv_event_t *e)
{
    net_scan();
}

static void on_forget_confirmed(lv_event_t *e)
{
    net_forget();
}

static void on_forget(lv_event_t *e)
{
    lv_obj_t *box = show_dialog("Forget this Wi-Fi?",
                                "The board stops connecting and stops setting its clock from the internet.");
    add_dialog_button(box, "Cancel", COLOR_BUTTON, NULL, NULL);
    add_dialog_button(box, "Forget", COLOR_STOP, on_forget_confirmed, NULL);
}

static void on_network(lv_event_t *e)
{
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    if (index >= s_wifi.status.network_count) {
        return;
    }
    const net_network_t *n = &s_wifi.status.networks[index];
    if (n->secured) {
        open_password(n->ssid);
    } else {
        net_connect(n->ssid, "");
    }
}

static void build_picker(lv_obj_t *scr)
{
    lv_obj_t *overlay = make_overlay(scr, "Wi-Fi", on_close_picker);
    lv_obj_t *header = lv_obj_get_child(overlay, 0);
    lv_obj_t *scan = make_button(header, 140, 48, "Scan", on_scan, NULL, &s_wifi.scan_label);
    lv_obj_align(scan, LV_ALIGN_RIGHT_MID, -110, 0);

    lv_obj_t *box = lv_obj_create(overlay);
    lv_obj_set_size(box, LV_PCT(100), 72);
    lv_obj_set_style_bg_color(box, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    s_wifi.state_label = make_label(box, &lv_font_montserrat_16, COLOR_TEXT, "");
    lv_obj_set_width(s_wifi.state_label, 300);
    lv_label_set_long_mode(s_wifi.state_label, LV_LABEL_LONG_WRAP);
    lv_obj_align(s_wifi.state_label, LV_ALIGN_LEFT_MID, 0, 0);
    s_wifi.forget_button = make_button(box, 52, 48, LV_SYMBOL_TRASH, on_forget, NULL, NULL);
    lv_obj_align(s_wifi.forget_button, LV_ALIGN_RIGHT_MID, 0, 0);

    for (int i = 0; i < NET_SCAN_MAX; i++) {
        lv_obj_t *row = lv_obj_create(overlay);
        lv_obj_set_size(row, LV_PCT(100), 60);
        lv_obj_set_style_bg_color(row, lv_color_hex(COLOR_PANEL), 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_radius(row, 12, 0);
        lv_obj_set_style_pad_hor(row, 12, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, on_network, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_wifi.row_name[i] = make_label(row, &lv_font_montserrat_20, COLOR_TEXT, "");
        lv_obj_set_width(s_wifi.row_name[i], 280);
        lv_label_set_long_mode(s_wifi.row_name[i], LV_LABEL_LONG_DOT);
        lv_obj_align(s_wifi.row_name[i], LV_ALIGN_LEFT_MID, 0, 0);
        s_wifi.row_detail[i] = make_label(row, &lv_font_montserrat_16, COLOR_MUTED, "");
        lv_obj_align(s_wifi.row_detail[i], LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
        s_wifi.rows[i] = row;
    }
    s_wifi.empty_label = make_label(overlay, &lv_font_montserrat_16, COLOR_MUTED,
                                    "Tap Scan to look for networks. Hidden networks are not listed.");
    lv_obj_set_width(s_wifi.empty_label, LV_PCT(100));
    lv_label_set_long_mode(s_wifi.empty_label, LV_LABEL_LONG_WRAP);
    s_wifi.picker = overlay;
}

void ui_wifi_refresh(void)
{
    if (lv_obj_has_flag(s_wifi.picker, LV_OBJ_FLAG_HIDDEN)) {
        return;
    }
    net_status(&s_wifi.status);
    const net_status_t *s = &s_wifi.status;

    char buf[96];
    ui_wifi_describe(buf, sizeof buf);
    if (s->state == NET_CONNECTED) {
        size_t len = strlen(buf);
        snprintf(buf + len, sizeof buf - len, "\nClock %s", s->time_synced ? "set from the internet" : "not synced yet");
    }
    set_text_if_changed(s_wifi.state_label, buf);
    if (s->state == NET_NOT_SET_UP) {
        lv_obj_add_flag(s_wifi.forget_button, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_remove_flag(s_wifi.forget_button, LV_OBJ_FLAG_HIDDEN);
    }
    set_text_if_changed(s_wifi.scan_label, s->scanning ? "Scanning" : "Scan");

    for (int i = 0; i < NET_SCAN_MAX; i++) {
        if (i >= s->network_count) {
            lv_obj_add_flag(s_wifi.rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const net_network_t *n = &s->networks[i];
        set_text_if_changed(s_wifi.row_name[i], n->ssid);
        snprintf(buf, sizeof buf, "%s%s", signal_word(n->rssi), n->secured ? "" : ", open");
        set_text_if_changed(s_wifi.row_detail[i], buf);
        lv_obj_remove_flag(s_wifi.rows[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (s->network_count == 0) {
        lv_obj_remove_flag(s_wifi.empty_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_wifi.empty_label, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_wifi_open(void)
{
    lv_obj_remove_flag(s_wifi.picker, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_wifi.picker);
    net_scan();
    ui_wifi_refresh();
}

void ui_wifi_build(lv_obj_t *scr)
{
    build_picker(scr);
    build_password(scr);
}
