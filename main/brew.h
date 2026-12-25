#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "device_id.h"

typedef struct {
    bool auto_start;
    float start_bar;
    uint32_t start_hold_ms;
    bool tare_on_start;
    bool auto_stop;
    float stop_bar;
    uint32_t stop_hold_ms;
} brew_settings_t;

/*
 * Ready waits for pressure or weight and then starts the shot; nothing starts by itself in any other state.
 * A stop, by hand or automatic, pauses the shot: it can be resumed, or finished, which clears it.
 * A Flair chamber can therefore be cleared in peace while paused or after finishing.
 */
typedef enum {
    SHOT_IDLE = 0,
    SHOT_READY,
    SHOT_RUNNING,
    SHOT_PAUSED,
} shot_state_t;

/* Scale commands the caller must send after a state change. */
typedef enum {
    BREW_ACT_NONE = 0,
    BREW_ACT_TARE = 1 << 0,
    BREW_ACT_TIMER_RESET = 1 << 1,
    BREW_ACT_TIMER_START = 1 << 2,
    BREW_ACT_TIMER_STOP = 1 << 3,
} brew_action_t;

typedef enum {
    BREW_MODE_ESPRESSO = 0,
    BREW_MODE_FILTER = 1,
    BREW_MODE_RATIO = 2, /* a live display with a stopwatch; nothing is saved */
    BREW_MODE_COUNT,
} brew_mode_t; /* saved with settings and shots, so the numbers must not change */

/* What Ready waits for. With nothing to wait for, a shot starts by hand. */
typedef enum {
    BREW_WAIT_NONE = 0,
    BREW_WAIT_PRESSURE,
    BREW_WAIT_WEIGHT,
} brew_wait_t;

/* Filter brews start once this much lands on the scale and stays there. */
#define BREW_POUR_START_G 2.0f
#define BREW_POUR_HOLD_MS 300

/* Flow rate is the weight gained over about this long on the brew scale. */
#define BREW_FLOW_WINDOW_MS 1000
#define BREW_FLOW_SAMPLES 24

/* Auto-stop ignores pressure dips during pre-infusion for this long. */
#define BREW_MIN_SHOT_MS 5000

/* Readings below this are the sensor at rest; the offset is not added to them. */
#define BREW_PRESSURE_REST_BAR 0.1f
#define BREW_PRESSURE_OFFSET_MAX_BAR 1.0f

typedef struct {
    brew_settings_t cfg;
    device_id_t brew_scale;
    brew_mode_t mode; /* only espresso has pressure, so only espresso stops by itself */

    bool connected[DEV_COUNT];
    float weight_g[DEV_COUNT];
    int battery_pct[DEV_COUNT];
    float pressure_bar;          /* with the offset applied */
    float pressure_offset_bar;   /* added to readings to match a reference gauge */

    bool has_dose; /* ground coffee in the basket or brewer */
    float dose_g;
    bool has_brew;
    float brew_g;

    shot_state_t shot;
    uint32_t shot_id;
    int64_t shot_start_ms;
    int64_t shot_end_ms;
    int64_t above_since_ms;
    int64_t below_since_ms;
    brew_wait_t ready_wait;
    float ready_base_g; /* scale reading that the pour is measured from while ready */
    bool stop_needs_rise; /* after Resume, auto-stop waits for pressure to build again */

    /* Recent brew scale readings, oldest first, for the flow rate. */
    int64_t flow_t_ms[BREW_FLOW_SAMPLES];
    float flow_g[BREW_FLOW_SAMPLES];
    uint8_t flow_count;
} brew_t;

void brew_init(brew_t *b, const brew_settings_t *cfg, device_id_t brew_scale);
void brew_set_connected(brew_t *b, device_id_t dev, bool connected);
void brew_set_pressure(brew_t *b, float bar);
void brew_set_weight(brew_t *b, device_id_t dev, float grams);
/* As brew_set_weight, and feeds the flow rate when dev is the brew scale. */
void brew_set_weight_at(brew_t *b, device_id_t dev, float grams, int64_t now_ms);
void brew_set_brew_scale(brew_t *b, device_id_t dev);
void brew_set_mode(brew_t *b, brew_mode_t mode);
const char *brew_mode_name(uint8_t mode);
const char *brew_mode_short_name(uint8_t mode);
void brew_set_battery(brew_t *b, device_id_t dev, int pct);

unsigned brew_tick(brew_t *b, int64_t now_ms);

/* Pressure alone is worth recording for espresso; the other modes need the brew scale. */
bool brew_can_start(const brew_t *b);
brew_wait_t brew_wait(const brew_t *b);
/* The main button: gets ready when there is something to wait for, else starts. Does nothing mid-shot. */
unsigned brew_begin(brew_t *b, int64_t now_ms);
/* Leaves ready without starting. */
void brew_cancel(brew_t *b);
unsigned brew_start(brew_t *b, int64_t now_ms);
/* Pauses a running shot and freezes its output, except in ratio mode, where the weight stays live. */
unsigned brew_stop(brew_t *b, int64_t now_ms);
/* Resumes a paused shot; its time keeps counting from the original start. */
unsigned brew_resume(brew_t *b);
/* Ends a paused shot and clears it, keeping the dose for the next. Save it first: nothing of it remains. */
unsigned brew_finish(brew_t *b);
void brew_set_pressure_offset(brew_t *b, float bar);

/* Ready, running or paused: the mode and scale are settled. */
bool brew_busy(const brew_t *b);

/* Clears the dose and the graph; refused while busy. */
unsigned brew_reset(brew_t *b);

/* The scale the dose is read from: the Timemore when connected, since grounds are weighed there, else the brew scale. */
device_id_t brew_dose_source(const brew_t *b);
void brew_register_dose(brew_t *b);
void brew_register_brew(brew_t *b);
void brew_set_dose(brew_t *b, bool has, float grams);
bool brew_dose_g(const brew_t *b, float *dose_out);

/* Grams per second gained on the brew scale over the last second; 0 when unknown or falling. */
float brew_flow_g_s(const brew_t *b, int64_t now_ms);

/* False when the brew scale was not connected at the stop, or is not connected now. */
bool brew_output_known(const brew_t *b);
float brew_output_g(const brew_t *b);
bool brew_ratio(const brew_t *b, float *ratio_out);
uint32_t brew_elapsed_ms(const brew_t *b, int64_t now_ms);
