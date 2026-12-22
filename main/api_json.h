#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "brew.h"
#include "history.h"

/* Buffered writer: text collects in buf and is handed to fn in pieces, so large bodies stream out. */
typedef void (*api_out_fn)(void *ctx, const char *text, size_t len);

typedef struct {
    api_out_fn fn;
    void *ctx;
    size_t len;
    char buf[512];
} api_writer_t;

void api_writer_init(api_writer_t *w, api_out_fn fn, void *ctx);
void api_writer_flush(api_writer_t *w);

typedef struct {
    const brew_t *brew;
    uint32_t elapsed_ms;
    float flow_g_s;
    int64_t now_utc;    /* 0 when the clock is not set */
    int utc_offset_min; /* minutes east of UTC */
    bool standby;
} api_live_t;

/* GET /api/live: what the screen shows right now. */
void api_write_live(api_writer_t *w, const api_live_t *live);

/* GET /api/shots: the saved shots, newest first, with their one-second curves. */
void api_write_shots(api_writer_t *w, const history_t *h, int utc_offset_min);

/* GET /api/shots?format=csv: one summary row per saved shot, newest first. */
void api_write_shots_csv(api_writer_t *w, const history_t *h, int utc_offset_min);
