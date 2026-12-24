#include "api_json.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "devices.h"

void api_writer_init(api_writer_t *w, api_out_fn fn, void *ctx)
{
    w->fn = fn;
    w->ctx = ctx;
    w->len = 0;
}

void api_writer_flush(api_writer_t *w)
{
    if (w->len > 0) {
        w->fn(w->ctx, w->buf, w->len);
        w->len = 0;
    }
}

static void put(api_writer_t *w, const char *fmt, ...)
{
    char piece[160];
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(piece, sizeof piece, fmt, args);
    va_end(args);
    if (n < 0) {
        return;
    }
    size_t len = (size_t)n < sizeof piece ? (size_t)n : sizeof piece - 1;
    if (w->len + len > sizeof w->buf) {
        api_writer_flush(w);
    }
    memcpy(w->buf + w->len, piece, len);
    w->len += len;
}

/* Values the board does not know are written as null, never as zero. */
static void put_number(api_writer_t *w, const char *key, bool known, double value, int decimals)
{
    if (known) {
        put(w, "\"%s\":%.*f", key, decimals, value);
    } else {
        put(w, "\"%s\":null", key);
    }
}

static void put_grams_dg(api_writer_t *w, const char *key, int16_t dg)
{
    put_number(w, key, dg != HISTORY_NO_WEIGHT, dg / 10.0, 1);
}

/* ISO 8601 local time with its offset, e.g. 2026-12-20T21:05:09+08:00. */
static void format_local(char *buf, size_t cap, int64_t utc, int offset_min)
{
    time_t local = (time_t)(utc + (int64_t)offset_min * 60);
    struct tm t;
    gmtime_r(&local, &t);
    size_t n = strftime(buf, cap, "%Y-%m-%dT%H:%M:%S", &t);
    int a = offset_min < 0 ? -offset_min : offset_min;
    snprintf(buf + n, cap - n, "%c%02d:%02d", offset_min < 0 ? '-' : '+', (a / 60) % 100, a % 60);
}

static void put_time(api_writer_t *w, const char *key, int64_t utc, int offset_min)
{
    if (utc == 0) {
        put(w, "\"%s\":null,\"%s_local\":null", key, key);
        return;
    }
    char local[32];
    format_local(local, sizeof local, utc, offset_min);
    put(w, "\"%s\":%lld,\"%s_local\":\"%s\"", key, (long long)utc, key, local);
}

static const char *shot_state_name(shot_state_t state)
{
    switch (state) {
    case SHOT_READY:
        return "ready";
    case SHOT_RUNNING:
        return "running";
    case SHOT_PAUSED:
        return "paused";
    case SHOT_DONE:
        return "done";
    default:
        return "idle";
    }
}

static const char *mode_key(uint8_t mode)
{
    static const char *const keys[BREW_MODE_COUNT] = {"espresso", "filter", "ratio"};
    return mode < BREW_MODE_COUNT ? keys[mode] : "unknown";
}

static const char *scale_key(uint8_t dev)
{
    return dev < DEV_COUNT ? device_desc((device_id_t)dev)->key : "unknown";
}

void api_write_live(api_writer_t *w, const api_live_t *live)
{
    const brew_t *b = live->brew;
    put(w, "{");
    put_time(w, "time", live->now_utc, live->utc_offset_min);
    put(w, ",\"standby\":%s,\"mode\":\"%s\"", live->standby ? "true" : "false", mode_key((uint8_t)b->mode));
    put(w, ",\"shot\":{\"state\":\"%s\",", shot_state_name(b->shot));
    put_number(w, "elapsed_s", b->shot != SHOT_IDLE && b->shot != SHOT_READY, live->elapsed_ms / 1000.0, 1);
    put(w, "},");
    put_number(w, "pressure_bar", b->connected[DEV_BOOKOO], b->pressure_bar, 2);
    put(w, ",\"brew_scale\":\"%s\",", scale_key((uint8_t)b->brew_scale));
    put_number(w, "weight_g", b->connected[b->brew_scale], b->weight_g[b->brew_scale], 1);
    put(w, ",");
    put_number(w, "flow_g_s", b->connected[b->brew_scale], live->flow_g_s, 1);
    put(w, ",");
    put_number(w, "dose_g", b->has_dose, b->dose_g, 1);
    put(w, ",");
    bool output_known = brew_output_known(b);
    put_number(w, "output_g", output_known, brew_output_g(b), 1);
    float ratio = 0;
    bool has_ratio = output_known && brew_ratio(b, &ratio);
    put(w, ",");
    put_number(w, "ratio", has_ratio, ratio, 2);
    put(w, ",\"devices\":[");
    for (int d = 0; d < DEV_COUNT; d++) {
        const device_desc_t *desc = device_desc((device_id_t)d);
        put(w, "%s{\"id\":\"%s\",\"name\":\"%s\",\"scale\":%s,\"connected\":%s,", d ? "," : "", desc->key,
            desc->label, desc->is_scale ? "true" : "false", b->connected[d] ? "true" : "false");
        put_number(w, "battery_pct", b->connected[d] && b->battery_pct[d] >= 0, b->battery_pct[d], 0);
        put(w, "}");
    }
    put(w, "]}\n");
    api_writer_flush(w);
}

void api_write_shots(api_writer_t *w, const history_t *h, int utc_offset_min)
{
    put(w, "{\"shots\":[");
    for (int i = 0; i < h->count; i++) {
        const brew_record_t *r = &h->records[i];
        put(w, "%s{\"number\":%lu,", i ? "," : "", (unsigned long)r->shot_number);
        put_time(w, "started_at", r->started_at, utc_offset_min);
        put(w, ",\"mode\":\"%s\",\"duration_s\":%.1f,", mode_key(r->mode), r->duration_ds / 10.0);
        put_grams_dg(w, "dose_g", history_dose_dg(r));
        put(w, ",");
        put_grams_dg(w, "output_g", r->output_dg);
        float ratio = 0;
        bool has_ratio = history_ratio(r, &ratio);
        put(w, ",");
        put_number(w, "ratio", has_ratio, ratio, 2);
        /* Espresso shots carry a pressure curve, filter brews a flow curve, ratio brews neither. */
        const char *line = r->mode == BREW_MODE_FILTER ? "flow_g_s" : "pressure_bar";
        bool has_line = r->mode != BREW_MODE_RATIO;
        put(w, ",");
        if (has_line) {
            put(w, "\"peak_%s\":%.1f,", line, r->peak_line_d / 10.0);
        }
        if (r->mode == BREW_MODE_ESPRESSO) {
            /* Already added to the pressures; subtract it for the raw sensor readings. */
            put(w, "\"pressure_offset_bar\":%.1f,", r->pressure_offset_dbar / 10.0);
        }
        put(w, "\"sample_interval_s\":1,");
        if (has_line) {
            put(w, "\"%s\":[", line);
            for (int s = 0; s < r->sample_count; s++) {
                put(w, "%s%.1f", s ? "," : "", r->line_d[s] / 10.0);
            }
            put(w, "],");
        }
        put(w, "\"weight_g\":[");
        for (int s = 0; s < r->sample_count; s++) {
            if (r->weight_dg[s] == HISTORY_NO_WEIGHT) {
                put(w, "%snull", s ? "," : "");
            } else {
                put(w, "%s%.1f", s ? "," : "", r->weight_dg[s] / 10.0);
            }
        }
        put(w, "]}");
    }
    put(w, "]}\n");
    api_writer_flush(w);
}

static void put_csv_grams(api_writer_t *w, int16_t dg)
{
    if (dg != HISTORY_NO_WEIGHT) {
        put(w, "%.1f", dg / 10.0);
    }
    put(w, ",");
}

void api_write_shots_csv(api_writer_t *w, const history_t *h, int utc_offset_min)
{
    put(w, "number,started_at_local,mode,duration_s,dose_g,output_g,ratio,peak_pressure_bar,pressure_offset_bar,peak_flow_g_s\r\n");
    for (int i = 0; i < h->count; i++) {
        const brew_record_t *r = &h->records[i];
        char local[32] = "";
        if (r->started_at != 0) {
            format_local(local, sizeof local, r->started_at, utc_offset_min);
        }
        put(w, "%lu,%s,%s,%.1f,", (unsigned long)r->shot_number, local, mode_key(r->mode), r->duration_ds / 10.0);
        put_csv_grams(w, history_dose_dg(r));
        put_csv_grams(w, r->output_dg);
        float ratio = 0;
        if (history_ratio(r, &ratio)) {
            put(w, "%.2f", ratio);
        }
        if (r->mode == BREW_MODE_FILTER) {
            put(w, ",,,%.1f\r\n", r->peak_line_d / 10.0);
        } else if (r->mode == BREW_MODE_RATIO) {
            put(w, ",,,\r\n");
        } else {
            put(w, ",%.1f,%.1f,\r\n", r->peak_line_d / 10.0, r->pressure_offset_dbar / 10.0);
        }
    }
    api_writer_flush(w);
}
