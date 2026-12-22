#include "rtc.h"

#include <stdlib.h>
#include <sys/time.h>

#include "bsp/esp-bsp.h"
#include "driver/i2c_master.h"
#include "esp_check.h"
#include "rtc_regs.h"
#include "settings.h"

static const char *TAG = "rtc";

#define PCF85063_ADDR 0x51
#define REG_SECONDS 0x04
#define I2C_TIMEOUT_MS 100

static i2c_master_dev_handle_t s_dev;
static volatile bool s_valid;
static int s_offset_min;

static void apply_time_zone(void)
{
    char tz[16];
    tz_posix_string(s_offset_min, tz, sizeof tz);
    setenv("TZ", tz, 1);
    tzset();
}

static esp_err_t write_chip(time_t utc_seconds)
{
    if (!s_dev) {
        return ESP_ERR_INVALID_STATE;
    }
    struct tm utc;
    gmtime_r(&utc_seconds, &utc);
    uint8_t frame[1 + RTC_TIME_REG_COUNT] = {REG_SECONDS};
    rtc_tm_to_regs(&utc, &frame[1]);
    return i2c_master_transmit(s_dev, frame, sizeof frame, I2C_TIMEOUT_MS);
}

esp_err_t rtc_start(void)
{
    s_offset_min = settings_load_utc_offset_min();
    apply_time_zone();

    ESP_RETURN_ON_ERROR(bsp_i2c_init(), TAG, "i2c init");
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = PCF85063_ADDR,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bsp_i2c_get_handle(), &cfg, &s_dev), TAG, "add device");

    const uint8_t reg = REG_SECONDS;
    uint8_t regs[RTC_TIME_REG_COUNT];
    ESP_RETURN_ON_ERROR(i2c_master_transmit_receive(s_dev, &reg, 1, regs, sizeof regs, I2C_TIMEOUT_MS), TAG,
                        "read time");
    struct tm utc;
    bool valid = rtc_regs_to_tm(regs, &utc);
    if (valid) {
        struct timeval tv = {.tv_sec = (time_t)rtc_utc_to_epoch(&utc)};
        settimeofday(&tv, NULL);
    }
    s_valid = valid;
    ESP_LOGI(TAG, "clock %s: %04d-%02d-%02d %02d:%02d UTC", valid ? "valid" : "not set", utc.tm_year + 1900,
             utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min);
    return ESP_OK;
}

bool rtc_time_valid(void)
{
    return s_valid;
}

esp_err_t rtc_set_local(const struct tm *local)
{
    struct tm t = *local;
    t.tm_isdst = 0;
    struct timeval tv = {.tv_sec = mktime(&t)}; /* mktime reads the time zone set by apply_time_zone */
    settimeofday(&tv, NULL);
    s_valid = true;
    return write_chip(tv.tv_sec);
}

esp_err_t rtc_store_system_time(void)
{
    s_valid = true;
    return write_chip(time(NULL));
}

int rtc_utc_offset_min(void)
{
    return s_offset_min;
}

void rtc_set_utc_offset_min(int offset_min)
{
    if (offset_min < TZ_MIN_OFFSET_MIN || offset_min > TZ_MAX_OFFSET_MIN || offset_min == s_offset_min) {
        return;
    }
    s_offset_min = offset_min;
    apply_time_zone();
    esp_err_t err = settings_save_utc_offset_min(offset_min);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "saving time zone failed: %s", esp_err_to_name(err));
    }
}
