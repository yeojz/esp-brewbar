#include "brew.h"

#include <string.h>

#define NO_TIME (-1)

static void clear_flow(brew_t *b)
{
    b->flow_count = 0;
}

void brew_init(brew_t *b, const brew_settings_t *cfg, device_id_t brew_scale)
{
    memset(b, 0, sizeof(*b));
    b->cfg = *cfg;
    b->brew_scale = brew_scale;
    for (int i = 0; i < DEV_COUNT; i++) {
        b->battery_pct[i] = -1;
    }
    b->above_since_ms = NO_TIME;
    b->below_since_ms = NO_TIME;
}

void brew_set_connected(brew_t *b, device_id_t dev, bool connected)
{
    b->connected[dev] = connected;
    if (!connected) {
        b->weight_g[dev] = 0;
        b->battery_pct[dev] = -1;
        if (dev == b->brew_scale) {
            clear_flow(b);
            if (b->shot == SHOT_READY && b->ready_wait == BREW_WAIT_WEIGHT) {
                brew_cancel(b); /* the first reading after it returns would look like a pour */
            }
        }
        if (dev == DEV_BOOKOO) {
            b->pressure_bar = 0;
        }
    }
}

void brew_set_pressure(brew_t *b, float bar)
{
    if (bar < BREW_PRESSURE_REST_BAR) {
        b->pressure_bar = bar;
        return;
    }
    float corrected = bar + b->pressure_offset_bar;
    b->pressure_bar = corrected > 0 ? corrected : 0;
}

void brew_set_pressure_offset(brew_t *b, float bar)
{
    if (bar > BREW_PRESSURE_OFFSET_MAX_BAR) {
        bar = BREW_PRESSURE_OFFSET_MAX_BAR;
    } else if (bar < -BREW_PRESSURE_OFFSET_MAX_BAR) {
        bar = -BREW_PRESSURE_OFFSET_MAX_BAR;
    }
    b->pressure_offset_bar = bar;
}

void brew_set_weight(brew_t *b, device_id_t dev, float grams)
{
    b->weight_g[dev] = grams;
}

void brew_set_weight_at(brew_t *b, device_id_t dev, float grams, int64_t now_ms)
{
    b->weight_g[dev] = grams;
    if (dev != b->brew_scale) {
        return;
    }
    if (b->flow_count == BREW_FLOW_SAMPLES) {
        memmove(&b->flow_t_ms[0], &b->flow_t_ms[1], sizeof(b->flow_t_ms[0]) * (BREW_FLOW_SAMPLES - 1));
        memmove(&b->flow_g[0], &b->flow_g[1], sizeof(b->flow_g[0]) * (BREW_FLOW_SAMPLES - 1));
        b->flow_count--;
    }
    b->flow_t_ms[b->flow_count] = now_ms;
    b->flow_g[b->flow_count] = grams;
    b->flow_count++;
}

void brew_set_brew_scale(brew_t *b, device_id_t dev)
{
    if (dev != b->brew_scale) {
        b->brew_scale = dev;
        clear_flow(b);
    }
}

void brew_set_mode(brew_t *b, brew_mode_t mode)
{
    b->mode = mode;
    b->above_since_ms = NO_TIME;
    b->below_since_ms = NO_TIME;
}

const char *brew_mode_name(uint8_t mode)
{
    static const char *const names[BREW_MODE_COUNT] = {"Espresso", "Filter", "Ratio"};
    return mode < BREW_MODE_COUNT ? names[mode] : "Unknown";
}

const char *brew_mode_short_name(uint8_t mode)
{
    return mode == BREW_MODE_ESPRESSO ? "Esp" : brew_mode_name(mode);
}

float brew_flow_g_s(const brew_t *b, int64_t now_ms)
{
    if (b->flow_count < 2 || !b->connected[b->brew_scale]) {
        return 0;
    }
    int newest = b->flow_count - 1;
    if (now_ms - b->flow_t_ms[newest] > 2 * BREW_FLOW_WINDOW_MS) {
        return 0; /* the scale stopped reporting */
    }
    int oldest = newest;
    while (oldest > 0 && b->flow_t_ms[newest] - b->flow_t_ms[oldest - 1] <= BREW_FLOW_WINDOW_MS) {
        oldest--;
    }
    int64_t dt_ms = b->flow_t_ms[newest] - b->flow_t_ms[oldest];
    if (dt_ms < BREW_FLOW_WINDOW_MS / 4) {
        return 0;
    }
    float flow = (b->flow_g[newest] - b->flow_g[oldest]) * 1000.0f / (float)dt_ms;
    return flow > 0 ? flow : 0;
}

void brew_set_battery(brew_t *b, device_id_t dev, int pct)
{
    b->battery_pct[dev] = pct;
}

bool brew_busy(const brew_t *b)
{
    return b->shot != SHOT_IDLE;
}

bool brew_can_start(const brew_t *b)
{
    return b->connected[b->brew_scale] || (b->mode == BREW_MODE_ESPRESSO && b->connected[DEV_BOOKOO]);
}

brew_wait_t brew_wait(const brew_t *b)
{
    if (!b->cfg.auto_start || b->mode == BREW_MODE_RATIO) {
        return BREW_WAIT_NONE;
    }
    if (b->mode == BREW_MODE_ESPRESSO) {
        return b->connected[DEV_BOOKOO] ? BREW_WAIT_PRESSURE : BREW_WAIT_NONE;
    }
    return BREW_WAIT_WEIGHT;
}

unsigned brew_begin(brew_t *b, int64_t now_ms)
{
    if (brew_busy(b) || !brew_can_start(b)) {
        return BREW_ACT_NONE;
    }
    brew_wait_t wait = brew_wait(b);
    if (wait == BREW_WAIT_NONE) {
        return brew_start(b, now_ms);
    }
    b->shot = SHOT_READY;
    b->shot_id++; /* the last shot's graph and record are done with */
    b->ready_wait = wait;
    b->ready_base_g = b->weight_g[b->brew_scale];
    b->has_brew = false;
    b->above_since_ms = NO_TIME;
    /* A pour is weighed from the start, so its tare cannot wait until the shot starts. */
    return wait == BREW_WAIT_WEIGHT && b->cfg.tare_on_start ? BREW_ACT_TARE : BREW_ACT_NONE;
}

void brew_cancel(brew_t *b)
{
    if (b->shot == SHOT_READY) {
        b->shot = SHOT_IDLE;
        b->above_since_ms = NO_TIME;
    }
}

unsigned brew_start(brew_t *b, int64_t now_ms)
{
    b->shot = SHOT_RUNNING;
    b->shot_id++;
    b->shot_start_ms = now_ms;
    b->shot_end_ms = NO_TIME;
    b->has_brew = false;
    b->below_since_ms = NO_TIME;
    b->stop_needs_rise = false;
    unsigned actions = BREW_ACT_TIMER_RESET | BREW_ACT_TIMER_START;
    if (b->cfg.tare_on_start && b->mode != BREW_MODE_RATIO) {
        actions |= BREW_ACT_TARE;
    }
    return actions;
}

unsigned brew_stop(brew_t *b, int64_t now_ms)
{
    if (b->shot != SHOT_RUNNING) {
        return BREW_ACT_NONE;
    }
    b->shot_end_ms = now_ms;
    b->shot = SHOT_PAUSED;
    b->above_since_ms = NO_TIME;
    b->below_since_ms = NO_TIME;
    if (b->mode != BREW_MODE_RATIO) {
        brew_register_brew(b);
    }
    return BREW_ACT_TIMER_STOP;
}

unsigned brew_resume(brew_t *b)
{
    if (b->shot != SHOT_PAUSED) {
        return BREW_ACT_NONE;
    }
    b->shot = SHOT_RUNNING;
    b->shot_end_ms = NO_TIME;
    b->has_brew = false;
    b->below_since_ms = NO_TIME;
    b->stop_needs_rise = true;
    return BREW_ACT_TIMER_START;
}

unsigned brew_finish(brew_t *b)
{
    if (b->shot != SHOT_PAUSED) {
        return BREW_ACT_NONE;
    }
    b->shot = SHOT_IDLE;
    b->shot_id++;
    b->has_brew = false;
    b->brew_g = 0;
    return BREW_ACT_TIMER_RESET;
}

unsigned brew_reset(brew_t *b)
{
    if (brew_busy(b)) {
        return BREW_ACT_NONE;
    }
    b->shot_id++;
    b->has_dose = false;
    b->dose_g = 0;
    return BREW_ACT_TIMER_RESET;
}

static bool held(int64_t *since_ms, bool condition, int64_t now_ms, uint32_t hold_ms)
{
    if (!condition) {
        *since_ms = NO_TIME;
        return false;
    }
    if (*since_ms == NO_TIME) {
        *since_ms = now_ms;
    }
    return now_ms - *since_ms >= (int64_t)hold_ms;
}

static unsigned tick_ready(brew_t *b, int64_t now_ms)
{
    if (b->ready_wait == BREW_WAIT_PRESSURE) {
        bool up = b->connected[DEV_BOOKOO] && b->pressure_bar >= b->cfg.start_bar;
        return held(&b->above_since_ms, up, now_ms, b->cfg.start_hold_ms) ? brew_start(b, now_ms) : BREW_ACT_NONE;
    }
    /*
     * The base follows the reading down while the tare takes effect, but not below zero, so lifting the
     * cup and putting it back does not count as a pour.
     */
    float grams = b->weight_g[b->brew_scale];
    float floor_g = grams > 0 ? grams : 0;
    if (floor_g < b->ready_base_g || b->ready_base_g < 0) {
        b->ready_base_g = floor_g;
    }
    if (!held(&b->above_since_ms, grams - b->ready_base_g >= BREW_POUR_START_G, now_ms, BREW_POUR_HOLD_MS)) {
        return BREW_ACT_NONE;
    }
    /* Counted from when the water landed, and without a tare, which would drop what was poured. */
    return brew_start(b, b->above_since_ms) & ~(unsigned)BREW_ACT_TARE;
}

unsigned brew_tick(brew_t *b, int64_t now_ms)
{
    if (b->shot == SHOT_READY) {
        return tick_ready(b, now_ms);
    }
    if (b->shot != SHOT_RUNNING || b->mode != BREW_MODE_ESPRESSO || !b->connected[DEV_BOOKOO]) {
        b->below_since_ms = NO_TIME;
        return BREW_ACT_NONE;
    }
    float bar = b->pressure_bar;
    if (b->stop_needs_rise) {
        b->stop_needs_rise = bar < b->cfg.start_bar;
        b->below_since_ms = NO_TIME;
        return BREW_ACT_NONE;
    }
    if (!b->cfg.auto_stop || now_ms - b->shot_start_ms < BREW_MIN_SHOT_MS) {
        b->below_since_ms = NO_TIME;
        return BREW_ACT_NONE;
    }
    if (held(&b->below_since_ms, bar < b->cfg.stop_bar, now_ms, b->cfg.stop_hold_ms)) {
        return brew_stop(b, now_ms);
    }
    return BREW_ACT_NONE;
}

device_id_t brew_dose_source(const brew_t *b)
{
    return b->connected[DEV_TIMEMORE] ? DEV_TIMEMORE : b->brew_scale;
}

void brew_set_dose(brew_t *b, bool has, float grams)
{
    b->has_dose = has;
    b->dose_g = has ? grams : 0;
}

void brew_register_dose(brew_t *b)
{
    brew_set_dose(b, true, b->weight_g[brew_dose_source(b)]);
}

void brew_register_brew(brew_t *b)
{
    b->brew_g = b->weight_g[b->brew_scale];
    b->has_brew = b->connected[b->brew_scale];
}

bool brew_output_known(const brew_t *b)
{
    return b->has_brew || b->connected[b->brew_scale];
}

float brew_output_g(const brew_t *b)
{
    return b->has_brew ? b->brew_g : b->weight_g[b->brew_scale];
}

bool brew_dose_g(const brew_t *b, float *dose_out)
{
    if (!b->has_dose) {
        return false;
    }
    *dose_out = b->dose_g;
    return true;
}

bool brew_ratio(const brew_t *b, float *ratio_out)
{
    float dose;
    if (!brew_output_known(b) || !brew_dose_g(b, &dose) || dose < 0.1f) {
        return false;
    }
    *ratio_out = brew_output_g(b) / dose;
    return true;
}

uint32_t brew_elapsed_ms(const brew_t *b, int64_t now_ms)
{
    if (b->shot == SHOT_IDLE || b->shot == SHOT_READY) {
        return 0;
    }
    int64_t end = b->shot == SHOT_RUNNING ? now_ms : b->shot_end_ms;
    return (uint32_t)(end - b->shot_start_ms);
}
