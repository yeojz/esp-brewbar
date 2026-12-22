#include "api_server.h"
#include "app_state.h"
#include "bsp/esp-bsp.h"
#include "display.h"
#include "esp_log.h"
#include "net.h"
#include "nvs_flash.h"
#include "rtc.h"
#include "ui.h"

static void init_nvs(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

void app_main(void)
{
    init_nvs();
    if (rtc_start() != ESP_OK) {
        ESP_LOGE("main", "clock chip not found, standby clock will show no time");
    }
    app_state_start();
    net_on_connected(api_server_start);
    net_start();

    bsp_display_start();
    bsp_display_backlight_on();
    bsp_display_lock(0);
    display_init();
    ui_start();
    bsp_display_unlock();
}
