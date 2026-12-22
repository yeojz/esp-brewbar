#include "api_server.h"

#include <string.h>
#include <time.h>

#include "api_json.h"
#include "app_state.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "rtc.h"

static const char *TAG = "api";

/* The dashboard page, built into the firmware; EMBED_TXTFILES adds a terminating zero. */
extern const char index_html_start[] asm("_binary_index_html_start");

static httpd_handle_t s_server;
static history_t s_history; /* too large for the server task's stack; requests are handled one at a time */

static void send_chunk(void *ctx, const char *text, size_t len)
{
    httpd_resp_send_chunk((httpd_req_t *)ctx, text, (ssize_t)len);
}

static void begin(httpd_req_t *req, api_writer_t *w, const char *type)
{
    httpd_resp_set_type(req, type);
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    api_writer_init(w, send_chunk, req);
}

static esp_err_t finish(httpd_req_t *req)
{
    return httpd_resp_send_chunk(req, NULL, 0);
}

static esp_err_t on_page(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    /* The page only loads its own inline code and icon, and reads this board's API. */
    httpd_resp_set_hdr(req, "Content-Security-Policy",
                       "default-src 'none'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; connect-src 'self'; "
                       "img-src data:; form-action 'none'; frame-ancestors 'none'");
    return httpd_resp_sendstr(req, index_html_start);
}

static esp_err_t on_live(httpd_req_t *req)
{
    static app_view_t view;
    app_view(&view);
    api_live_t live = {
        .brew = &view.brew,
        .elapsed_ms = brew_elapsed_ms(&view.brew, view.now_ms),
        .flow_g_s = brew_flow_g_s(&view.brew, view.now_ms),
        .now_utc = rtc_time_valid() ? (int64_t)time(NULL) : 0,
        .utc_offset_min = rtc_utc_offset_min(),
        .standby = view.standby,
    };
    api_writer_t w;
    begin(req, &w, "application/json");
    api_write_live(&w, &live);
    return finish(req);
}

/* Reads ?format= from the query string; JSON when it is absent. */
static bool wants_csv(httpd_req_t *req, bool *valid)
{
    *valid = true;
    char query[48];
    char format[8];
    if (httpd_req_get_url_query_str(req, query, sizeof query) != ESP_OK ||
        httpd_query_key_value(query, "format", format, sizeof format) != ESP_OK) {
        return false;
    }
    if (strcmp(format, "csv") == 0) {
        return true;
    }
    *valid = strcmp(format, "json") == 0;
    return false;
}

static esp_err_t on_shots(httpd_req_t *req)
{
    bool valid;
    bool csv = wants_csv(req, &valid);
    if (!valid) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "format must be json or csv");
    }
    app_history_snapshot(&s_history);
    api_writer_t w;
    if (csv) {
        begin(req, &w, "text/csv");
        httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=\"shots.csv\"");
        api_write_shots_csv(&w, &s_history, rtc_utc_offset_min());
    } else {
        begin(req, &w, "application/json");
        api_write_shots(&w, &s_history, rtc_utc_offset_min());
    }
    return finish(req);
}

void api_server_start(void)
{
    if (s_server) {
        return;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_open_sockets = 3;
    cfg.lru_purge_enable = true;
    cfg.max_uri_handlers = 3;
    cfg.stack_size = 6144;
    if (httpd_start(&s_server, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "server did not start");
        s_server = NULL;
        return;
    }
    /* GET handlers only: any other method gets 405 from the server itself. */
    static const httpd_uri_t routes[] = {
        {.uri = "/", .method = HTTP_GET, .handler = on_page},
        {.uri = "/api/live", .method = HTTP_GET, .handler = on_live},
        {.uri = "/api/shots", .method = HTTP_GET, .handler = on_shots},
    };
    for (size_t i = 0; i < sizeof routes / sizeof routes[0]; i++) {
        httpd_register_uri_handler(s_server, &routes[i]);
    }
    ESP_LOGI(TAG, "read-only API listening on port 80");
}
