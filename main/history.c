#include "history.h"

#include "brew.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/* Saved shots keep their layout: mode took over padding, so started_at must not move. */
_Static_assert(offsetof(brew_record_t, started_at) == 8, "brew_record_t layout changed; bump HISTORY_VERSION");

void history_init(history_t *h)
{
    memset(h, 0, sizeof(*h));
    h->next_shot_number = 1;
}

void history_clear(history_t *h)
{
    uint32_t next = h->next_shot_number;
    history_init(h);
    h->next_shot_number = next;
}

bool history_remove(history_t *h, uint32_t shot_number)
{
    for (int i = 0; i < h->count; i++) {
        if (h->records[i].shot_number == shot_number) {
            memmove(&h->records[i], &h->records[i + 1], sizeof(brew_record_t) * (h->count - i - 1));
            h->count--;
            memset(&h->records[h->count], 0, sizeof(brew_record_t));
            return true;
        }
    }
    return false;
}

void history_push(history_t *h, const brew_record_t *record)
{
    memmove(&h->records[1], &h->records[0], sizeof(brew_record_t) * (HISTORY_SIZE - 1));
    h->records[0] = *record;
    h->records[0].shot_number = h->next_shot_number++;
    if (h->count < HISTORY_SIZE) {
        h->count++;
    }
}

int16_t history_grams_to_dg(bool known, float grams)
{
    if (!known) {
        return HISTORY_NO_WEIGHT;
    }
    long dg = lroundf(grams * 10);
    if (dg > INT16_MAX) {
        return INT16_MAX;
    }
    if (dg <= HISTORY_NO_WEIGHT) {
        return HISTORY_NO_WEIGHT + 1;
    }
    return (int16_t)dg;
}

static uint8_t to_tenths(float value)
{
    long dbar = lroundf(value * 10);
    if (dbar < 0) {
        return 0;
    }
    return dbar > UINT8_MAX ? UINT8_MAX : (uint8_t)dbar;
}

void recorder_begin(shot_recorder_t *r, int64_t started_at, uint8_t brew_scale, uint8_t mode,
                    float pressure_offset_bar)
{
    memset(r, 0, sizeof(*r));
    r->active = true;
    r->record.started_at = started_at;
    r->record.brew_scale = brew_scale;
    r->record.mode = mode;
    if (mode == BREW_MODE_ESPRESSO) {
        r->record.pressure_offset_dbar = (int8_t)lroundf(pressure_offset_bar * 10);
    }
    r->record.legacy_bean_dg = HISTORY_NO_WEIGHT;
    r->record.dose_dg = HISTORY_NO_WEIGHT;
    r->record.output_dg = HISTORY_NO_WEIGHT;
}

void recorder_sample(shot_recorder_t *r, uint32_t elapsed_ms, float line, float weight_g)
{
    if (!r->active) {
        return;
    }
    if (line > r->peak_line) {
        r->peak_line = line;
    }
    uint32_t index = elapsed_ms / 1000;
    if (index >= HISTORY_SAMPLES) {
        return;
    }
    /* Fill any seconds skipped since the last sample so the curve has no gaps. */
    for (uint32_t i = r->record.sample_count; i <= index; i++) {
        r->record.line_d[i] = to_tenths(line);
        r->record.weight_dg[i] = history_grams_to_dg(!isnan(weight_g), weight_g);
    }
    if (index + 1 > r->record.sample_count) {
        r->record.sample_count = (uint8_t)(index + 1);
    }
}

bool recorder_finish(shot_recorder_t *r, uint32_t duration_ms, brew_record_t *out)
{
    if (!r->active) {
        return false;
    }
    r->active = false;
    if (duration_ms < HISTORY_MIN_SHOT_MS) {
        return false;
    }
    *out = r->record;
    out->duration_ds = (uint16_t)(duration_ms / 100);
    out->peak_line_d = to_tenths(r->peak_line);
    return true;
}

int16_t history_dose_dg(const brew_record_t *r)
{
    return r->dose_dg != HISTORY_NO_WEIGHT ? r->dose_dg : r->legacy_bean_dg;
}

bool history_ratio(const brew_record_t *r, float *ratio_out)
{
    int16_t dose = history_dose_dg(r);
    if (dose == HISTORY_NO_WEIGHT || dose <= 0 || r->output_dg == HISTORY_NO_WEIGHT) {
        return false;
    }
    *ratio_out = (float)r->output_dg / dose;
    return true;
}
