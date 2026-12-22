#include "ui_widgets.h"

lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_label_set_text(label, text);
    return label;
}

lv_obj_t *make_button(lv_obj_t *parent, int32_t w, int32_t h, const char *text, lv_event_cb_t cb,
                             void *user_data, lv_obj_t **label_out)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_color(btn, lv_color_hex(COLOR_BUTTON), 0);
    lv_obj_set_style_radius(btn, 10, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user_data);
    lv_obj_t *label = make_label(btn, &lv_font_montserrat_20, COLOR_TEXT, text);
    lv_obj_center(label);
    if (label_out) {
        *label_out = label;
    }
    return btn;
}

lv_obj_t *make_panel(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h)
{
    lv_obj_t *panel = lv_obj_create(parent);
    lv_obj_set_pos(panel, x, y);
    lv_obj_set_size(panel, w, h);
    lv_obj_set_style_bg_color(panel, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_border_width(panel, 0, 0);
    lv_obj_set_style_radius(panel, 12, 0);
    lv_obj_set_style_pad_all(panel, 8, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
    return panel;
}

lv_obj_t *make_overlay(lv_obj_t *scr, const char *title, lv_event_cb_t on_close)
{
    lv_obj_t *overlay = lv_obj_create(scr);
    lv_obj_set_size(overlay, 480, 480);
    lv_obj_set_pos(overlay, 0, 0);
    lv_obj_set_style_bg_color(overlay, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_border_width(overlay, 0, 0);
    lv_obj_set_style_radius(overlay, 0, 0);
    lv_obj_set_style_pad_all(overlay, 12, 0);
    lv_obj_set_flex_flow(overlay, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(overlay, 10, 0);

    lv_obj_t *header = lv_obj_create(overlay);
    lv_obj_set_size(header, LV_PCT(100), 52);
    lv_obj_set_style_bg_opa(header, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_all(header, 0, 0);
    lv_obj_clear_flag(header, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *title_label = make_label(header, &lv_font_montserrat_28, COLOR_TEXT, title);
    lv_obj_align(title_label, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *close = make_button(header, 100, 48, "Done", on_close, NULL, NULL);
    lv_obj_align(close, LV_ALIGN_RIGHT_MID, 0, 0);

    lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    return overlay;
}

static void close_dialog(lv_event_t *e)
{
    lv_obj_t *button = lv_event_get_target(e);
    lv_msgbox_close_async(lv_obj_get_parent(lv_obj_get_parent(button)));
}

lv_obj_t *show_dialog(const char *title, const char *text)
{
    lv_obj_t *box = lv_msgbox_create(NULL);
    lv_obj_set_width(box, 420);
    lv_obj_set_style_bg_color(box, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_text_color(box, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_t *title_label = lv_msgbox_add_title(box, title);
    lv_obj_set_style_text_font(title_label, &lv_font_montserrat_20, 0);
    lv_obj_t *body = lv_msgbox_add_text(box, text);
    lv_obj_set_style_text_font(body, &lv_font_montserrat_16, 0);
    return box;
}

lv_obj_t *add_dialog_button(lv_obj_t *box, const char *text, uint32_t color, lv_event_cb_t cb,
                                   void *user_data)
{
    lv_obj_t *button = lv_msgbox_add_footer_button(box, text);
    lv_obj_set_height(button, 52);
    lv_obj_set_style_bg_color(button, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(button, &lv_font_montserrat_20, 0);
    if (cb) {
        lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, user_data);
    }
    lv_obj_add_event_cb(button, close_dialog, LV_EVENT_CLICKED, NULL);
    return button;
}
