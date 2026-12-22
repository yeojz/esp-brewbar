idf_component_register(
    SRCS
        api_json.c
        api_server.c
        app_main.c
        app_state.c
        ble_link.c
        brew.c
        devices.c
        display.c
        history.c
        icon_moon.c
        net.c
        protocol.c
        rtc.c
        rtc_regs.c
        settings.c
        ui.c
        ui_clock.c
        ui_history.c
        ui_splash.c
        ui_wifi.c
        ui_widgets.c
    INCLUDE_DIRS .
    EMBED_TXTFILES web/index.html
    REQUIRES bt nvs_flash esp_timer esp_driver_i2c esp_wifi esp_netif esp_event esp_http_server
)
