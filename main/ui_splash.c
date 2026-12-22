#include "ui_splash.h"

#include "lvgl.h"
#include "ui_widgets.h"

#define DRAW_MS 1400
#define HOLD_MS 800
#define CURVE_W 320
#define CURVE_H 130
#define LINE_WIDTH 5

/* A shot in miniature: pre-infusion, ramp and decline, with the output rising underneath. */
static const lv_point_precise_t PRESSURE[] = {
    {4, 126}, {16, 104}, {28, 98}, {52, 100}, {76, 98}, {90, 78}, {104, 42}, {116, 18}, {130, 8},
    {150, 8}, {180, 14}, {210, 20}, {240, 28}, {270, 37}, {296, 46}, {316, 54},
};
static const lv_point_precise_t WEIGHT[] = {
    {4, 126}, {24, 126}, {44, 126}, {64, 126}, {84, 126}, {100, 125}, {116, 121}, {134, 115}, {154, 107},
    {176, 98}, {198, 88}, {220, 78}, {244, 66}, {268, 54}, {292, 42}, {316, 30},
};
#define POINT_COUNT (sizeof PRESSURE / sizeof PRESSURE[0])
_Static_assert(sizeof WEIGHT == sizeof PRESSURE, "both curves draw point by point together");

static lv_obj_t *s_splash; /* NULL when not on screen */

static lv_obj_t *add_curve(lv_obj_t *parent, uint32_t color)
{
    lv_obj_t *line = lv_line_create(parent);
    lv_obj_set_size(line, CURVE_W, CURVE_H);
    lv_obj_align(line, LV_ALIGN_CENTER, 0, -70);
    lv_obj_set_style_line_color(line, lv_color_hex(color), 0);
    lv_obj_set_style_line_width(line, LINE_WIDTH, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    return line;
}

static void draw_pressure(void *line, int32_t count)
{
    lv_line_set_points(line, PRESSURE, (uint32_t)count);
}

static void draw_weight(void *line, int32_t count)
{
    lv_line_set_points(line, WEIGHT, (uint32_t)count);
}

static void animate(lv_obj_t *line, lv_anim_exec_xcb_t draw)
{
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, line);
    lv_anim_set_exec_cb(&anim, draw);
    lv_anim_set_values(&anim, 2, POINT_COUNT);
    lv_anim_set_duration(&anim, DRAW_MS);
    lv_anim_start(&anim);
}

static void on_tap(lv_event_t *e)
{
    /* Deleting it also cancels the delayed delete and the animations. */
    lv_obj_delete_async(lv_event_get_current_target(e));
}

static void on_deleted(lv_event_t *e)
{
    s_splash = NULL;
}

static void build(void)
{
    if (s_splash) {
        return;
    }
    lv_obj_t *splash = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(splash);
    lv_obj_set_size(splash, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(splash, lv_color_hex(COLOR_BG), 0);
    lv_obj_set_style_bg_opa(splash, LV_OPA_COVER, 0);
    lv_obj_add_flag(splash, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(splash, on_tap, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(splash, on_deleted, LV_EVENT_DELETE, NULL);
    s_splash = splash;

    animate(add_curve(splash, COLOR_WEIGHT), draw_weight);
    animate(add_curve(splash, COLOR_PRESSURE), draw_pressure);

    lv_obj_t *brew = make_label(splash, &lv_font_montserrat_48, COLOR_TEXT, "Brew");
    lv_obj_t *bar = make_label(splash, &lv_font_montserrat_48, COLOR_PRESSURE, "Bar");
    lv_obj_update_layout(splash);
    int32_t brew_w = lv_obj_get_width(brew);
    int32_t bar_w = lv_obj_get_width(bar);
    lv_obj_align(brew, LV_ALIGN_CENTER, -bar_w / 2, 50);
    lv_obj_align(bar, LV_ALIGN_CENTER, brew_w / 2, 50);

    lv_obj_t *tagline = make_label(splash, &lv_font_montserrat_16, COLOR_MUTED, "Espresso and pour-over monitor");
    lv_obj_align(tagline, LV_ALIGN_CENTER, 0, 96);
}

void ui_splash_show(void)
{
    build();
    lv_obj_delete_delayed(s_splash, DRAW_MS + HOLD_MS);
}

void ui_splash_open(void)
{
    build();
}

void ui_splash_close(void)
{
    if (s_splash) {
        lv_obj_delete(s_splash);
    }
}
