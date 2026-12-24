#include "ui_clock.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "display.h"
#include "rtc.h"
#include "ui_widgets.h"

#define YEAR_FIRST 2025
#define YEAR_COUNT 16

typedef enum {
    ROLLER_HOUR,
    ROLLER_MINUTE,
    ROLLER_DAY,
    ROLLER_MONTH,
    ROLLER_YEAR,
    ROLLER_COUNT,
} roller_id_t;

static struct {
    lv_obj_t *standby;
    lv_obj_t *time_label;
    lv_obj_t *date_label;
    lv_obj_t *hint_label;
    bool standby_shown;
    int shown_minute;

    lv_obj_t *setter;
    lv_obj_t *rollers[ROLLER_COUNT];
} s_clock = {.shown_minute = -1};

static bool local_now(struct tm *out)
{
    if (!rtc_time_valid()) {
        return false;
    }
    time_t now = time(NULL);
    localtime_r(&now, out);
    return true;
}

void ui_clock_describe_now(char *buf, size_t cap)
{
    struct tm now;
    if (!local_now(&now)) {
        snprintf(buf, cap, "Not set");
        return;
    }
    strftime(buf, cap, "%H:%M, %d %b %Y", &now);
}

/* Standby */

static void on_start_brewing(lv_event_t *e)
{
    app_set_mode((brew_mode_t)(intptr_t)lv_event_get_user_data(e));
    app_set_standby(false);
}

static void build_standby(lv_obj_t *scr)
{
    lv_obj_t *standby = lv_obj_create(scr);
    lv_obj_set_size(standby, 480, 480);
    lv_obj_set_pos(standby, 0, 0);
    lv_obj_set_style_bg_color(standby, lv_color_hex(0x000000), 0);
    lv_obj_set_style_border_width(standby, 0, 0);
    lv_obj_set_style_radius(standby, 0, 0);
    lv_obj_clear_flag(standby, LV_OBJ_FLAG_SCROLLABLE);

    s_clock.time_label = make_label(standby, &lv_font_montserrat_48, COLOR_TEXT, "--:--");
    lv_obj_set_style_transform_scale(s_clock.time_label, 512, 0);
    lv_obj_set_style_transform_pivot_x(s_clock.time_label, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(s_clock.time_label, LV_PCT(50), 0);
    lv_obj_align(s_clock.time_label, LV_ALIGN_CENTER, 0, -90);

    s_clock.date_label = make_label(standby, &lv_font_montserrat_28, COLOR_MUTED, "");
    lv_obj_set_style_text_align(s_clock.date_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_clock.date_label, 6, 0);
    lv_obj_align(s_clock.date_label, LV_ALIGN_CENTER, 0, 20);

    s_clock.hint_label = make_label(standby, &lv_font_montserrat_16, COLOR_MUTED,
                                    "Set the time in Settings, under Clock");
    lv_obj_align(s_clock.hint_label, LV_ALIGN_CENTER, 0, 50);

    for (int m = 0; m < BREW_MODE_COUNT; m++) {
        lv_obj_t *label = NULL;
        lv_obj_t *start = make_button(standby, 136, 80, brew_mode_short_name((uint8_t)m), on_start_brewing,
                                      (void *)(intptr_t)m, &label);
        lv_obj_set_style_text_font(label, &lv_font_montserrat_28, 0);
        lv_obj_set_style_bg_color(start, lv_color_hex(0x1f3d2b), 0);
        lv_obj_set_style_text_color(label, lv_color_hex(COLOR_READY), 0);
        lv_obj_align(start, LV_ALIGN_BOTTOM_MID, (m - 1) * 150, -40);
    }

    lv_obj_add_flag(standby, LV_OBJ_FLAG_HIDDEN);
    s_clock.standby = standby;
}

static void refresh_clock_labels(void)
{
    struct tm now;
    bool valid = local_now(&now);
    int minute = valid ? now.tm_hour * 60 + now.tm_min : -2;
    if (minute == s_clock.shown_minute) {
        return;
    }
    s_clock.shown_minute = minute;
    char buf[48];
    if (valid) {
        strftime(buf, sizeof buf, "%H:%M", &now);
        lv_label_set_text(s_clock.time_label, buf);
        strftime(buf, sizeof buf, "%A\n%d %B %Y", &now);
        lv_label_set_text(s_clock.date_label, buf);
        lv_obj_add_flag(s_clock.hint_label, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_label_set_text(s_clock.time_label, "--:--");
        lv_label_set_text(s_clock.date_label, "");
        lv_obj_remove_flag(s_clock.hint_label, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_clock_refresh(const app_view_t *view)
{
    if (view->standby != s_clock.standby_shown) {
        s_clock.standby_shown = view->standby;
        if (view->standby) {
            s_clock.shown_minute = -1;
            lv_obj_remove_flag(s_clock.standby, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_clock.standby);
            display_set_standby(true);
        } else {
            lv_obj_add_flag(s_clock.standby, LV_OBJ_FLAG_HIDDEN);
            display_set_standby(false);
        }
    }
    if (view->standby) {
        refresh_clock_labels();
    }
}

/* Set time */

static int days_in_month(int year, int month0)
{
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return month0 == 1 && leap ? 29 : days[month0];
}

static void on_save_time(lv_event_t *e)
{
    struct tm t = {0};
    t.tm_hour = (int)lv_roller_get_selected(s_clock.rollers[ROLLER_HOUR]);
    t.tm_min = (int)lv_roller_get_selected(s_clock.rollers[ROLLER_MINUTE]);
    t.tm_mon = (int)lv_roller_get_selected(s_clock.rollers[ROLLER_MONTH]);
    t.tm_year = YEAR_FIRST + (int)lv_roller_get_selected(s_clock.rollers[ROLLER_YEAR]) - 1900;
    int day = (int)lv_roller_get_selected(s_clock.rollers[ROLLER_DAY]) + 1;
    int max_day = days_in_month(t.tm_year + 1900, t.tm_mon);
    t.tm_mday = day > max_day ? max_day : day;
    if (rtc_set_local(&t) != ESP_OK) {
        LV_LOG_WARN("saving the time to the clock chip failed");
    }
    s_clock.shown_minute = -1;
    lv_obj_add_flag(s_clock.setter, LV_OBJ_FLAG_HIDDEN);
}

static void fill_numbers(char *buf, size_t cap, int first, int count, bool two_digits)
{
    size_t used = 0;
    for (int i = 0; i < count && used < cap; i++) {
        used += snprintf(buf + used, cap - used, two_digits ? "%02d%s" : "%d%s", first + i, i + 1 < count ? "\n" : "");
    }
}

static lv_obj_t *make_roller(lv_obj_t *parent, const char *caption, const char *options, int32_t width)
{
    lv_obj_t *column = lv_obj_create(parent);
    lv_obj_set_size(column, width, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(column, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(column, 0, 0);
    lv_obj_set_style_pad_all(column, 0, 0);
    lv_obj_set_flex_flow(column, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(column, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(column, LV_OBJ_FLAG_SCROLLABLE);

    make_label(column, &lv_font_montserrat_16, COLOR_MUTED, caption);
    lv_obj_t *roller = lv_roller_create(column);
    lv_roller_set_options(roller, options, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(roller, 4);
    lv_obj_set_width(roller, width);
    lv_obj_set_style_text_font(roller, &lv_font_montserrat_20, 0);
    lv_obj_set_style_bg_color(roller, lv_color_hex(COLOR_PANEL), 0);
    lv_obj_set_style_text_color(roller, lv_color_hex(COLOR_TEXT), 0);
    lv_obj_set_style_border_width(roller, 0, 0);
    lv_obj_set_style_bg_color(roller, lv_color_hex(COLOR_WEIGHT), LV_PART_SELECTED);
    lv_obj_set_style_text_color(roller, lv_color_hex(COLOR_BG), LV_PART_SELECTED);
    return roller;
}

static void build_setter(lv_obj_t *scr)
{
    lv_obj_t *overlay = make_overlay(scr, "Set time", on_save_time);
    lv_obj_t *row = lv_obj_create(overlay);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

    static char hours[24 * 3];
    static char minutes[60 * 3];
    static char days[31 * 3];
    static char years[YEAR_COUNT * 5];
    fill_numbers(hours, sizeof hours, 0, 24, true);
    fill_numbers(minutes, sizeof minutes, 0, 60, true);
    fill_numbers(days, sizeof days, 1, 31, false);
    fill_numbers(years, sizeof years, YEAR_FIRST, YEAR_COUNT, false);

    s_clock.rollers[ROLLER_HOUR] = make_roller(row, "Hour", hours, 76);
    s_clock.rollers[ROLLER_MINUTE] = make_roller(row, "Minute", minutes, 76);
    s_clock.rollers[ROLLER_DAY] = make_roller(row, "Day", days, 76);
    s_clock.rollers[ROLLER_MONTH] =
        make_roller(row, "Month", "Jan\nFeb\nMar\nApr\nMay\nJun\nJul\nAug\nSep\nOct\nNov\nDec", 90);
    s_clock.rollers[ROLLER_YEAR] = make_roller(row, "Year", years, 100);

    lv_obj_t *hint = make_label(overlay, &lv_font_montserrat_16, COLOR_MUTED,
                                "Done saves the time to the board's clock, which keeps it while powered.");
    lv_obj_set_width(hint, LV_PCT(100));
    lv_label_set_long_mode(hint, LV_LABEL_LONG_WRAP);
    s_clock.setter = overlay;
}

void ui_clock_open_time_setter(void)
{
    struct tm now;
    if (!local_now(&now)) {
        memset(&now, 0, sizeof now);
        now.tm_hour = 12;
        now.tm_mday = 1;
        now.tm_year = 2026 - 1900;
    }
    int year_index = now.tm_year + 1900 - YEAR_FIRST;
    if (year_index < 0 || year_index >= YEAR_COUNT) {
        year_index = 0;
    }
    lv_roller_set_selected(s_clock.rollers[ROLLER_HOUR], (uint32_t)now.tm_hour, LV_ANIM_OFF);
    lv_roller_set_selected(s_clock.rollers[ROLLER_MINUTE], (uint32_t)now.tm_min, LV_ANIM_OFF);
    lv_roller_set_selected(s_clock.rollers[ROLLER_DAY], (uint32_t)(now.tm_mday - 1), LV_ANIM_OFF);
    lv_roller_set_selected(s_clock.rollers[ROLLER_MONTH], (uint32_t)now.tm_mon, LV_ANIM_OFF);
    lv_roller_set_selected(s_clock.rollers[ROLLER_YEAR], (uint32_t)year_index, LV_ANIM_OFF);
    lv_obj_remove_flag(s_clock.setter, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_clock.setter);
}

void ui_clock_build(lv_obj_t *scr)
{
    build_setter(scr);
    build_standby(scr);
}
