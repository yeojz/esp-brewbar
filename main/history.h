#pragma once

#include <stdbool.h>
#include <stdint.h>

#define HISTORY_SIZE 5
#define HISTORY_SAMPLES 90 /* one per second */
#define HISTORY_MIN_SHOT_MS 5000
#define HISTORY_NO_WEIGHT INT16_MIN

/*
 * Stored in flash as-is, so fields only ever take over spare space: mode sits in what was padding, and
 * legacy_bean_dg holds the bean weight of shots saved before the dose replaced bean and ground weights.
 */
typedef struct {
    uint32_t shot_number;
    uint8_t mode;             /* brew_mode_t */
    /*
     * Espresso: the pressure offset in tenths of a bar, already added to line_d and peak_line_d;
     * subtract it for the raw sensor reading. 0 for other modes and for shots saved before offsets existed.
     */
    int8_t pressure_offset_dbar;
    uint8_t reserved[2];
    int64_t started_at;       /* seconds since 1970 (UTC), 0 when the clock was not set */
    uint16_t duration_ds;     /* tenths of a second */
    int16_t legacy_bean_dg;   /* tenths of a gram, HISTORY_NO_WEIGHT when unknown */
    int16_t dose_dg;
    int16_t output_dg;
    uint8_t peak_line_d;      /* highest value of line_d */
    uint8_t brew_scale;
    uint8_t sample_count;
    /* Tenths of a bar for espresso, tenths of a gram per second (flow) for filter, 0 for ratio. */
    uint8_t line_d[HISTORY_SAMPLES];
    int16_t weight_dg[HISTORY_SAMPLES];
} brew_record_t;

/* Newest first. */
typedef struct {
    uint8_t count;
    uint32_t next_shot_number;
    brew_record_t records[HISTORY_SIZE];
} history_t;

void history_init(history_t *h);
void history_clear(history_t *h);

/* Removes the record with this shot number; returns false when it is not there. */
bool history_remove(history_t *h, uint32_t shot_number);

/* Adds a record as the newest, dropping the oldest when full, and numbers it. */
void history_push(history_t *h, const brew_record_t *record);

/* Records the shot while it runs. */
typedef struct {
    bool active;
    brew_record_t record;
    float peak_line;
} shot_recorder_t;

void recorder_begin(shot_recorder_t *r, int64_t started_at, uint8_t brew_scale, uint8_t mode,
                    float pressure_offset_bar);
/* line is pressure in bar for espresso, flow in g/s for filter; weight_g is NAN when unknown. */
void recorder_sample(shot_recorder_t *r, uint32_t elapsed_ms, float line, float weight_g);

/* Returns false when the shot was too short to keep. */
bool recorder_finish(shot_recorder_t *r, uint32_t duration_ms, brew_record_t *out);

int16_t history_grams_to_dg(bool known, float grams);

/* The dose, falling back to the bean weight of older shots; HISTORY_NO_WEIGHT when neither is known. */
int16_t history_dose_dg(const brew_record_t *r);
/* Output divided by dose; false when either is unknown. */
bool history_ratio(const brew_record_t *r, float *ratio_out);
