#include "ui_history.h"

#include <stdio.h>
#include <time.h>

#include "app_state.h"
#include "devices.h"
#include "history.h"
#include "ui_widgets.h"

static struct {
    history_t history;
    lv_obj_t *list_panel;
    lv_obj_t *rows[HISTORY_SIZE];
    lv_obj_t *row_title[HISTORY_SIZE];
    lv_obj_t *row_detail[HISTORY_SIZE];
    lv_obj_t *empty_label;

    lv_obj_t *detail_panel;
    lv_obj_t *detail_title;
    lv_obj_t *detail_values;
    lv_obj_t *chart;
    lv_chart_series_t *pressure_series;
    lv_chart_series_t *weight_series;
    lv_obj_t *weight_axis_label;
    lv_obj_t *line_axis_label;
    uint32_t detail_shot_number;
} s_hist;

static void format_grams(char *buf, size_t cap, int16_t dg)
{
    if (dg == HISTORY_NO_WEIGHT) {
        snprintf(buf, cap, "--");
    } else {
        snprintf(buf, cap, "%.1f g", dg / 10.0);
    }
}

static void format_ratio(char *buf, size_t cap, const brew_record_t *r)
{
    float ratio;
    if (history_ratio(r, &ratio)) {
        snprintf(buf, cap, "1:%.1f", (double)ratio);
    } else {
        snprintf(buf, cap, "--");
    }
}

static void format_title(char *buf, size_t cap, const brew_record_t *r)
{
    if (r->started_at == 0) {
        snprintf(buf, cap, "Shot %lu", (unsigned long)r->shot_number);
        return;
    }
    time_t t = (time_t)r->started_at;
    struct tm when;
    localtime_r(&t, &when);
    char stamp[24];
    strftime(stamp, sizeof stamp, "%d %b, %H:%M", &when);
    snprintf(buf, cap, "Shot %lu, %s", (unsigned long)r->shot_number, stamp);
}

/* Detail */

static void on_close_detail(lv_event_t *e)
{
    lv_obj_add_flag(s_hist.detail_panel, LV_OBJ_FLAG_HIDDEN);
}

static void refresh_list(void);

static void on_delete_confirmed(lv_event_t *e)
{
    app_history_remove(s_hist.detail_shot_number);
    lv_obj_add_flag(s_hist.detail_panel, LV_OBJ_FLAG_HIDDEN);
    refresh_list();
}

static void on_delete(lv_event_t *e)
{
    char title[40];
    snprintf(title, sizeof title, "Delete shot %lu?", (unsigned long)s_hist.detail_shot_number);
    lv_obj_t *box = show_dialog(title, "Only this shot is deleted. This cannot be undone.");
    add_dialog_button(box, "Cancel", COLOR_BUTTON, NULL, NULL);
    add_dialog_button(box, "Delete", COLOR_STOP, on_delete_confirmed, NULL);
}

static void show_detail(const brew_record_t *r)
{
    s_hist.detail_shot_number = r->shot_number;
    char title[48];
    format_title(title, sizeof title, r);
    lv_label_set_text(s_hist.detail_title, title);

    bool has_line = r->mode != BREW_MODE_RATIO; /* ratio brews record weight only */
    const char *unit = r->mode == BREW_MODE_FILTER ? "g/s" : "bar";
    char dose[16], output[16], ratio[16], peak[24] = "", offset[40] = "", text[256];
    if (has_line) {
        snprintf(peak, sizeof peak, "    Peak %.1f %s", r->peak_line_d / 10.0, unit);
    }
    if (r->pressure_offset_dbar != 0) {
        snprintf(offset, sizeof offset, "\nPressure offset %+.1f bar", r->pressure_offset_dbar / 10.0);
    }
    format_grams(dose, sizeof dose, history_dose_dg(r));
    format_grams(output, sizeof output, r->output_dg);
    format_ratio(ratio, sizeof ratio, r);
    snprintf(text, sizeof text, "%s    Dose %s\nOutput %s    Ratio %s\nTime %.1f s%s%s",
             brew_mode_name(r->mode), dose, output, ratio, r->duration_ds / 10.0, peak, offset);
    lv_label_set_text(s_hist.detail_values, text);

    lv_label_set_text_fmt(s_hist.line_axis_label, has_line ? "12 %s" : "", unit);
    lv_chart_set_all_values(s_hist.chart, s_hist.pressure_series, LV_CHART_POINT_NONE);
    lv_chart_set_all_values(s_hist.chart, s_hist.weight_series, LV_CHART_POINT_NONE);
    int32_t max_weight_dg = 600;
    for (uint32_t i = 0; i < r->sample_count; i++) {
        lv_chart_set_series_value_by_id(s_hist.chart, s_hist.pressure_series, i,
                                       has_line ? r->line_d[i] : LV_CHART_POINT_NONE);
        lv_chart_set_series_value_by_id(s_hist.chart, s_hist.weight_series, i,
                                       r->weight_dg[i] == HISTORY_NO_WEIGHT ? LV_CHART_POINT_NONE : r->weight_dg[i]);
        if (r->weight_dg[i] > max_weight_dg) {
            max_weight_dg = r->weight_dg[i];
        }
    }
    int32_t axis_g = (max_weight_dg / 10 / 20 + (max_weight_dg > 600 ? 1 : 0)) * 20;
    if (axis_g < 60) {
        axis_g = 60;
    }
    lv_chart_set_axis_range(s_hist.chart, LV_CHART_AXIS_SECONDARY_Y, 0, axis_g * 10);
    lv_label_set_text_fmt(s_hist.weight_axis_label, "%d g", (int)axis_g);
    lv_chart_refresh(s_hist.chart);

    lv_obj_remove_flag(s_hist.detail_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_hist.detail_panel);
}

static void build_detail(lv_obj_t *scr)
{
    lv_obj_t *overlay = make_overlay(scr, "", on_close_detail);
    lv_obj_t *header = lv_obj_get_child(overlay, 0);
    s_hist.detail_title = lv_obj_get_child(header, 0);
    lv_obj_set_style_text_font(s_hist.detail_title, &lv_font_montserrat_20, 0);
    lv_obj_t *delete_button = make_button(header, 52, 48, LV_SYMBOL_TRASH, on_delete, NULL, NULL);
    lv_obj_align(delete_button, LV_ALIGN_RIGHT_MID, -110, 0);

    s_hist.detail_values = make_label(overlay, &lv_font_montserrat_20, COLOR_TEXT, "");
    lv_obj_set_width(s_hist.detail_values, LV_PCT(100));
    lv_obj_set_style_text_line_space(s_hist.detail_values, 6, 0);

    lv_obj_t *panel = lv_obj_create(overlay);
    lv_obj_set_size(panel, LV_PCT(100), 200);
    lv_obj_set_style_bg_color(panel, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_border_width(panel, 0, 0);
    lv_obj_set_style_radius(panel, 12, 0);
    lv_obj_set_style_pad_all(panel, 8, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *chart = lv_chart_create(panel);
    lv_obj_set_size(chart, LV_PCT(100), 160);
    lv_obj_align(chart, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart, HISTORY_SAMPLES);
    lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y, 0, 120);
    lv_chart_set_axis_range(chart, LV_CHART_AXIS_SECONDARY_Y, 0, 600);
    lv_chart_set_div_line_count(chart, 4, 6);
    lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(chart, 0, 0);
    lv_obj_set_style_line_color(chart, lv_color_hex(0x30353b), LV_PART_MAIN);
    lv_obj_set_style_size(chart, 0, 0, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(chart, 3, LV_PART_ITEMS);
    s_hist.pressure_series = lv_chart_add_series(chart, lv_color_hex(COLOR_PRESSURE), LV_CHART_AXIS_PRIMARY_Y);
    s_hist.weight_series = lv_chart_add_series(chart, lv_color_hex(COLOR_WEIGHT), LV_CHART_AXIS_SECONDARY_Y);
    s_hist.chart = chart;

    s_hist.line_axis_label = make_label(panel, &lv_font_montserrat_16, COLOR_PRESSURE, "12 bar");
    lv_obj_align(s_hist.line_axis_label, LV_ALIGN_TOP_LEFT, 0, 0);
    lv_obj_t *span = make_label(panel, &lv_font_montserrat_16, COLOR_MUTED, "90 s");
    lv_obj_align(span, LV_ALIGN_TOP_MID, 0, 0);
    s_hist.weight_axis_label = make_label(panel, &lv_font_montserrat_16, COLOR_WEIGHT, "60 g");
    lv_obj_align(s_hist.weight_axis_label, LV_ALIGN_TOP_RIGHT, 0, 0);

    s_hist.detail_panel = overlay;
}

/* List */

static void refresh_list(void)
{
    app_history_snapshot(&s_hist.history);
    char title[48], dose[16], output[16], ratio[16], detail[96];
    for (int i = 0; i < HISTORY_SIZE; i++) {
        if (i >= s_hist.history.count) {
            lv_obj_add_flag(s_hist.rows[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        const brew_record_t *r = &s_hist.history.records[i];
        format_title(title, sizeof title, r);
        format_grams(dose, sizeof dose, history_dose_dg(r));
        format_grams(output, sizeof output, r->output_dg);
        format_ratio(ratio, sizeof ratio, r);
        snprintf(detail, sizeof detail, "%s: %s in, %s out, %s, %.1f s", brew_mode_short_name(r->mode),
                 dose, output, ratio, r->duration_ds / 10.0);
        lv_label_set_text(s_hist.row_title[i], title);
        lv_label_set_text(s_hist.row_detail[i], detail);
        lv_obj_remove_flag(s_hist.rows[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (s_hist.history.count == 0) {
        lv_obj_remove_flag(s_hist.empty_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_hist.empty_label, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_close_list(lv_event_t *e)
{
    lv_obj_add_flag(s_hist.list_panel, LV_OBJ_FLAG_HIDDEN);
}

static void on_row(lv_event_t *e)
{
    int index = (int)(intptr_t)lv_event_get_user_data(e);
    if (index < s_hist.history.count) {
        show_detail(&s_hist.history.records[index]);
    }
}

static void on_clear_confirmed(lv_event_t *e)
{
    app_history_clear();
    refresh_list();
}

static void on_clear(lv_event_t *e)
{
    lv_obj_t *box = show_dialog("Clear shot history?", "All saved shots are deleted. This cannot be undone.");
    add_dialog_button(box, "Cancel", COLOR_BUTTON, NULL, NULL);
    add_dialog_button(box, "Clear", COLOR_STOP, on_clear_confirmed, NULL);
}

static void build_list(lv_obj_t *scr)
{
    lv_obj_t *overlay = make_overlay(scr, "Last shots", on_close_list);
    lv_obj_t *header = lv_obj_get_child(overlay, 0);
    lv_obj_t *clear = make_button(header, 100, 48, "Clear", on_clear, NULL, NULL);
    lv_obj_align(clear, LV_ALIGN_RIGHT_MID, -110, 0);

    for (int i = 0; i < HISTORY_SIZE; i++) {
        lv_obj_t *row = lv_obj_create(overlay);
        lv_obj_set_size(row, LV_PCT(100), 68);
        lv_obj_set_style_bg_color(row, lv_color_hex(COLOR_PANEL), 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_radius(row, 12, 0);
        lv_obj_set_style_pad_all(row, 8, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(row, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        s_hist.row_title[i] = make_label(row, &lv_font_montserrat_16, COLOR_TEXT, "");
        lv_obj_align(s_hist.row_title[i], LV_ALIGN_TOP_LEFT, 0, 0);
        s_hist.row_detail[i] = make_label(row, &lv_font_montserrat_16, COLOR_MUTED, "");
        lv_obj_align(s_hist.row_detail[i], LV_ALIGN_BOTTOM_LEFT, 0, 0);
        lv_obj_t *chevron = make_label(row, &lv_font_montserrat_16, COLOR_MUTED, LV_SYMBOL_RIGHT);
        lv_obj_align(chevron, LV_ALIGN_RIGHT_MID, 0, 0);
        s_hist.rows[i] = row;
    }
    s_hist.empty_label = make_label(overlay, &lv_font_montserrat_16, COLOR_MUTED,
                                    "No shots yet. Shots longer than 5 seconds are saved here when they stop, "
                                    "and the oldest is dropped after five.");
    lv_obj_set_width(s_hist.empty_label, LV_PCT(100));
    lv_label_set_long_mode(s_hist.empty_label, LV_LABEL_LONG_WRAP);
    s_hist.list_panel = overlay;
}

void ui_history_open(void)
{
    refresh_list();
    lv_obj_remove_flag(s_hist.list_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_hist.list_panel);
}

void ui_history_build(lv_obj_t *scr)
{
    build_list(scr);
    build_detail(scr);
}
