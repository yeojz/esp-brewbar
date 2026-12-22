#include "net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "rtc.h"

static const char *TAG = "net";

#define HOSTNAME "esp-brewbar"
#define RETRY_MIN_MS 2000
#define RETRY_MAX_MS 60000
#define NTP_SERVER "pool.ntp.org"

static SemaphoreHandle_t s_lock;
static net_status_t s_status;
static esp_netif_t *s_netif;
static esp_timer_handle_t s_retry_timer;
static uint32_t s_retry_ms = RETRY_MIN_MS;
static bool s_sntp_started;
static net_connected_cb_t s_on_connected;

static void lock(void)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(s_lock);
}

static bool has_saved_network(char ssid_out[NET_SSID_MAX])
{
    wifi_config_t cfg;
    if (esp_wifi_get_config(WIFI_IF_STA, &cfg) != ESP_OK || cfg.sta.ssid[0] == '\0') {
        return false;
    }
    memcpy(ssid_out, cfg.sta.ssid, NET_SSID_MAX - 1);
    ssid_out[NET_SSID_MAX - 1] = '\0';
    return true;
}

static void on_time_synced(struct timeval *tv)
{
    esp_err_t err = rtc_store_system_time();
    ESP_LOGI(TAG, "time synced from the internet%s", err == ESP_OK ? "" : ", but the clock chip write failed");
    lock();
    s_status.time_synced = true;
    unlock();
}

static void start_sntp(void)
{
    if (s_sntp_started) {
        esp_netif_sntp_start();
        return;
    }
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(NTP_SERVER);
    cfg.sync_cb = on_time_synced;
    if (esp_netif_sntp_init(&cfg) == ESP_OK) {
        s_sntp_started = true;
    }
}

static void connect_now(void)
{
    lock();
    s_status.state = NET_CONNECTING;
    unlock();
    esp_wifi_connect();
}

static void on_retry(void *arg)
{
    char ssid[NET_SSID_MAX];
    if (has_saved_network(ssid)) {
        connect_now();
    }
}

static void schedule_retry(void)
{
    esp_timer_stop(s_retry_timer);
    esp_timer_start_once(s_retry_timer, (uint64_t)s_retry_ms * 1000);
    s_retry_ms = s_retry_ms * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : s_retry_ms * 2;
}

static void collect_scan(void)
{
    uint16_t count = 0;
    esp_wifi_scan_get_ap_num(&count);
    wifi_ap_record_t *records = calloc(count ? count : 1, sizeof(*records));
    if (!records) {
        esp_wifi_clear_ap_list();
        return;
    }
    esp_wifi_scan_get_ap_records(&count, records); /* sorted strongest first by default */
    lock();
    s_status.network_count = 0;
    for (uint16_t i = 0; i < count && s_status.network_count < NET_SCAN_MAX; i++) {
        const char *name = (const char *)records[i].ssid;
        if (name[0] == '\0') {
            continue; /* hidden network */
        }
        bool seen = false;
        for (int j = 0; j < s_status.network_count; j++) {
            seen |= strcmp(s_status.networks[j].ssid, name) == 0;
        }
        if (seen) {
            continue;
        }
        net_network_t *n = &s_status.networks[s_status.network_count++];
        strlcpy(n->ssid, name, sizeof n->ssid);
        n->rssi = records[i].rssi;
        n->secured = records[i].authmode != WIFI_AUTH_OPEN;
    }
    s_status.scanning = false;
    unlock();
    free(records);
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        char ssid[NET_SSID_MAX];
        if (has_saved_network(ssid)) {
            connect_now();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *ev = data;
        char ssid[NET_SSID_MAX];
        bool saved = has_saved_network(ssid);
        lock();
        s_status.ip[0] = '\0';
        if (!saved) {
            s_status.state = NET_NOT_SET_UP;
        } else if (ev->reason == WIFI_REASON_AUTH_FAIL || ev->reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                   ev->reason == WIFI_REASON_HANDSHAKE_TIMEOUT || ev->reason == WIFI_REASON_MIC_FAILURE) {
            s_status.state = NET_WRONG_PASSWORD;
        } else if (ev->reason == WIFI_REASON_NO_AP_FOUND) {
            s_status.state = NET_NOT_FOUND;
        } else {
            s_status.state = NET_CONNECTING;
        }
        unlock();
        ESP_LOGI(TAG, "disconnected, reason %d", ev->reason);
        if (saved) {
            schedule_retry();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        collect_scan();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = data;
        s_retry_ms = RETRY_MIN_MS;
        lock();
        s_status.state = NET_CONNECTED;
        snprintf(s_status.ip, sizeof s_status.ip, IPSTR, IP2STR(&ev->ip_info.ip));
        has_saved_network(s_status.ssid);
        ESP_LOGI(TAG, "connected to \"%s\" as %s", s_status.ssid, s_status.ip);
        unlock();
        start_sntp();
        if (s_on_connected) {
            s_on_connected();
        }
    }
}

void net_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t err = esp_event_loop_create_default();
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(err);
    }
    s_netif = esp_netif_create_default_wifi_sta();
    esp_netif_set_hostname(s_netif, HOSTNAME);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event, NULL));

    const esp_timer_create_args_t timer = {.callback = on_retry, .name = "wifi_retry"};
    ESP_ERROR_CHECK(esp_timer_create(&timer, &s_retry_timer));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    lock();
    s_status.state = has_saved_network(s_status.ssid) ? NET_CONNECTING : NET_NOT_SET_UP;
    unlock();
}

void net_status(net_status_t *out)
{
    lock();
    *out = s_status;
    unlock();
}

void net_scan(void)
{
    lock();
    bool busy = s_status.scanning;
    s_status.scanning = true;
    unlock();
    if (busy) {
        return;
    }
    /* A scan pauses a connection attempt, which is fine: the retry timer starts it again. */
    if (esp_wifi_scan_start(NULL, false) != ESP_OK) {
        lock();
        s_status.scanning = false;
        unlock();
    }
}

void net_connect(const char *ssid, const char *password)
{
    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.sta.ssid, ssid, sizeof cfg.sta.ssid);
    strlcpy((char *)cfg.sta.password, password, sizeof cfg.sta.password);
    cfg.sta.threshold.authmode = password[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    cfg.sta.pmf_cfg.capable = true;
    esp_timer_stop(s_retry_timer);
    s_retry_ms = RETRY_MIN_MS;
    esp_wifi_disconnect();
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg)); /* the driver keeps it in flash */
    lock();
    strlcpy(s_status.ssid, ssid, sizeof s_status.ssid);
    unlock();
    connect_now();
}

void net_forget(void)
{
    esp_timer_stop(s_retry_timer);
    wifi_config_t cfg = {0};
    esp_wifi_set_config(WIFI_IF_STA, &cfg);
    esp_wifi_disconnect();
    lock();
    s_status.state = NET_NOT_SET_UP;
    s_status.ssid[0] = '\0';
    s_status.ip[0] = '\0';
    unlock();
}

void net_on_connected(net_connected_cb_t cb)
{
    s_on_connected = cb;
}
