#include "display.h"

#include "bsp/esp-bsp.h"
#include "esp_log.h"
#include "lvgl.h"
#include "settings.h"

static const char *TAG = "display";

static uint8_t s_brightness_pct = 100;
static uint8_t s_rotation;
static bool s_standby;

static void apply_brightness(void)
{
    uint8_t pct = s_brightness_pct;
    if (s_standby && pct > DISPLAY_STANDBY_BRIGHTNESS_PCT) {
        pct = DISPLAY_STANDBY_BRIGHTNESS_PCT;
    }
    bsp_display_brightness_set(pct);
}

void display_init(void)
{
    settings_load_display(&s_brightness_pct, &s_rotation);
    if (s_brightness_pct < DISPLAY_MIN_BRIGHTNESS_PCT || s_brightness_pct > 100) {
        s_brightness_pct = 100;
    }
    s_rotation &= 3;
    display_set_rotation(s_rotation);
    apply_brightness();
}

uint8_t display_brightness_pct(void)
{
    return s_brightness_pct;
}

uint8_t display_rotation(void)
{
    return s_rotation;
}

void display_set_brightness(uint8_t pct)
{
    s_brightness_pct = pct < DISPLAY_MIN_BRIGHTNESS_PCT ? DISPLAY_MIN_BRIGHTNESS_PCT : (pct > 100 ? 100 : pct);
    apply_brightness();
}

void display_set_rotation(uint8_t quarter_turns)
{
    static const lv_display_rotation_t rotations[] = {
        LV_DISPLAY_ROTATION_0, LV_DISPLAY_ROTATION_90, LV_DISPLAY_ROTATION_180, LV_DISPLAY_ROTATION_270};
    s_rotation = quarter_turns & 3;
    lv_display_set_rotation(lv_display_get_default(), rotations[s_rotation]);
}

void display_save(void)
{
    esp_err_t err = settings_save_display(s_brightness_pct, s_rotation);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving display settings failed: %s", esp_err_to_name(err));
    }
}

void display_set_standby(bool standby)
{
    s_standby = standby;
    apply_brightness();
}
