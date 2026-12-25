#include <math.h>
#include <stdio.h>
#include <string.h>

#include "brew.h"
#include "history.h"
#include "api_json.h"
#include "protocol.h"
#include "rtc_regs.h"

static int failures;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);                        \
            failures++;                                                                  \
        }                                                                                \
    } while (0)

#define NEAR(a, b) (fabsf((a) - (b)) < 0.001f)

static void test_bookoo(void)
{
    const uint8_t frame[10] = {0x03, 0x0b, 0x00, 0x00, 0x02, 0x6c, 87, 0, 0, 0};
    float bar = 0;
    int battery = -1;
    CHECK(bookoo_parse(frame, sizeof frame, &bar, &battery));
    CHECK(NEAR(bar, 6.20f) && battery == 87);

    const uint8_t negative[10] = {0, 0, 0, 0, 0xff, 0xfb, 0, 0, 0, 0};
    CHECK(bookoo_parse(negative, sizeof negative, &bar, &battery));
    CHECK(NEAR(bar, -0.05f));

    CHECK(!bookoo_parse(frame, 9, &bar, &battery));
}

static void test_felicita(void)
{
    uint8_t frame[18];
    memcpy(frame, "\x01\x02+003640g \x00\x00\x00\x00\x90\x00\x00", 18);
    scale_frame_t out = {0};
    CHECK(felicita_parse(frame, sizeof frame, &out));
    CHECK(out.has_weight && NEAR(out.weight_g, 36.40f));
    CHECK(out.has_battery && out.battery_pct == 51);

    frame[2] = '-';
    CHECK(felicita_parse(frame, sizeof frame, &out));
    CHECK(NEAR(out.weight_g, -36.40f));

    frame[5] = 'x';
    CHECK(!felicita_parse(frame, sizeof frame, &out));
}

static void test_timemore(void)
{
    uint8_t tare[16];
    size_t n = timemore_build(0x03, 0x0d, NULL, 0, tare, sizeof tare);
    CHECK(n == 8);
    uint16_t crc = crc16_ibm(tare, 6);
    CHECK(tare[6] == (crc >> 8) && tare[7] == (crc & 0xff));

    const uint8_t weight_payload[8] = {0x00, 0x00, 0x00, 0xb6, 0, 0, 0, 0};
    uint8_t frame[32];
    size_t len = timemore_build(0x01, 0x01, weight_payload, sizeof weight_payload, frame, sizeof frame);
    scale_frame_t out = {0};
    CHECK(timemore_parse(frame, len, &out));
    CHECK(out.has_weight && NEAR(out.weight_g, 18.2f));

    const uint8_t negative_payload[8] = {0xff, 0xff, 0xff, 0xfb, 0, 0, 0, 0};
    len = timemore_build(0x01, 0x01, negative_payload, sizeof negative_payload, frame, sizeof frame);
    CHECK(timemore_parse(frame, len, &out));
    CHECK(NEAR(out.weight_g, -0.5f));

    const uint8_t truncated[7] = {0xa5, 0x5a, 0x01, 0x01, 0x00, 0x08, 0x00};
    scale_frame_t none = {0};
    CHECK(!timemore_parse(truncated, sizeof truncated, &none));
}

static brew_settings_t defaults(void)
{
    brew_settings_t s = {
        .auto_start = true,
        .start_bar = 0.5f,
        .start_hold_ms = 300,
        .tare_on_start = true,
        .auto_stop = true,
        .stop_bar = 0.3f,
        .stop_hold_ms = 1500,
    };
    return s;
}

static void test_auto_start_and_stop(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_connected(&b, DEV_BOOKOO, true);
    brew_set_connected(&b, DEV_FELICITA, true);

    /* Pressure alone starts nothing: the shot has to be made ready first. */
    brew_set_pressure(&b, 0.8f);
    brew_tick(&b, 0);
    CHECK(brew_tick(&b, 900) == BREW_ACT_NONE && b.shot == SHOT_IDLE);
    CHECK(brew_begin(&b, 950) == BREW_ACT_NONE && b.shot == SHOT_READY);
    CHECK(brew_elapsed_ms(&b, 960) == 0);

    CHECK(brew_tick(&b, 1000) == BREW_ACT_NONE);
    CHECK(brew_tick(&b, 1200) == BREW_ACT_NONE);
    unsigned act = brew_tick(&b, 1300);
    CHECK(act == (BREW_ACT_TARE | BREW_ACT_TIMER_RESET | BREW_ACT_TIMER_START));
    CHECK(b.shot == SHOT_RUNNING);

    /* A pre-infusion dip inside the minimum shot time is ignored. */
    brew_set_pressure(&b, 0.1f);
    CHECK(brew_tick(&b, 2000) == BREW_ACT_NONE);
    CHECK(brew_tick(&b, 5000) == BREW_ACT_NONE);
    CHECK(b.shot == SHOT_RUNNING);

    brew_set_pressure(&b, 9.0f);
    brew_set_weight(&b, DEV_FELICITA, 36.4f);
    CHECK(brew_tick(&b, 20000) == BREW_ACT_NONE);
    brew_set_pressure(&b, 0.1f);
    CHECK(brew_tick(&b, 30000) == BREW_ACT_NONE);
    CHECK(brew_tick(&b, 31500) == BREW_ACT_TIMER_STOP);
    CHECK(b.shot == SHOT_PAUSED);
    CHECK(b.has_brew && NEAR(b.brew_g, 36.4f));
    CHECK(brew_elapsed_ms(&b, 99999) == 30200);
    brew_set_dose(&b, true, 18.0f);
    uint32_t id = b.shot_id;
    CHECK(brew_finish(&b) == BREW_ACT_TIMER_RESET && b.shot == SHOT_IDLE);
    /* a clean screen for the next shot, with the dose kept */
    CHECK(brew_elapsed_ms(&b, 99999) == 0 && !b.has_brew && b.shot_id != id && b.has_dose);
}

static void test_paused_shot_waits_for_resume_or_finish(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_connected(&b, DEV_BOOKOO, true);
    brew_set_connected(&b, DEV_FELICITA, true);
    brew_set_pressure(&b, 9.0f);
    brew_start(&b, 0);
    brew_set_weight(&b, DEV_FELICITA, 20.0f);
    CHECK(brew_stop(&b, 15000) == BREW_ACT_TIMER_STOP && b.shot == SHOT_PAUSED);

    /* Clearing a Flair chamber: pressure drops and rises again, and nothing starts or ends by itself. */
    brew_set_pressure(&b, 0.0f);
    CHECK(brew_tick(&b, 16000) == BREW_ACT_NONE);
    brew_set_pressure(&b, 3.0f);
    CHECK(brew_tick(&b, 17000) == BREW_ACT_NONE);
    CHECK(brew_tick(&b, 19000) == BREW_ACT_NONE && b.shot == SHOT_PAUSED && b.shot_id == 1);
    CHECK(brew_reset(&b) == BREW_ACT_NONE && b.shot == SHOT_PAUSED);
    CHECK(brew_elapsed_ms(&b, 19000) == 15000);

    /* Resume carries on with the same shot, counting time from the original start. */
    CHECK(brew_resume(&b) == BREW_ACT_TIMER_START);
    CHECK(b.shot == SHOT_RUNNING && b.shot_id == 1 && !b.has_brew);
    CHECK(brew_elapsed_ms(&b, 20000) == 20000);

    /* After Resume, auto-stop waits for pressure to build again before it watches for the drop. */
    brew_set_pressure(&b, 0.2f);
    CHECK(brew_tick(&b, 21000) == BREW_ACT_NONE);
    CHECK(brew_tick(&b, 25000) == BREW_ACT_NONE && b.shot == SHOT_RUNNING);
    brew_set_pressure(&b, 6.0f);
    CHECK(brew_tick(&b, 26000) == BREW_ACT_NONE);
    brew_set_pressure(&b, 0.2f);
    CHECK(brew_tick(&b, 27000) == BREW_ACT_NONE);
    CHECK(brew_tick(&b, 29000) == BREW_ACT_TIMER_STOP && b.shot == SHOT_PAUSED);

    /* Its time ends at the last stop; once finished, pressure starts nothing until Ready. */
    CHECK(brew_elapsed_ms(&b, 60000) == 29000);
    brew_finish(&b);
    CHECK(b.shot == SHOT_IDLE);
    brew_set_pressure(&b, 3.0f);
    brew_tick(&b, 30000);
    CHECK(brew_tick(&b, 31000) == BREW_ACT_NONE && b.shot == SHOT_IDLE);
    CHECK(brew_resume(&b) == BREW_ACT_NONE && brew_finish(&b) == BREW_ACT_NONE);
}

static void test_pressure_offset(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_pressure_offset(&b, 0.4f);
    brew_set_pressure(&b, 9.0f);
    CHECK(NEAR(b.pressure_bar, 9.4f));
    brew_set_pressure(&b, 0.05f); /* at rest: no offset, so it cannot trigger auto-start */
    CHECK(NEAR(b.pressure_bar, 0.05f));
    brew_set_pressure_offset(&b, -0.5f);
    brew_set_pressure(&b, 0.3f);
    CHECK(b.pressure_bar == 0);
    brew_set_pressure_offset(&b, 5.0f);
    CHECK(NEAR(b.pressure_offset_bar, BREW_PRESSURE_OFFSET_MAX_BAR));
}

static void test_nothing_starts_after_finish(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_connected(&b, DEV_BOOKOO, true);
    brew_set_pressure(&b, 2.0f);
    brew_start(&b, 0);
    brew_stop(&b, 10000);
    brew_finish(&b);

    CHECK(brew_tick(&b, 11000) == BREW_ACT_NONE);
    CHECK(brew_tick(&b, 20000) == BREW_ACT_NONE);
    brew_set_pressure(&b, 0.0f);
    CHECK(brew_tick(&b, 21000) == BREW_ACT_NONE);
    brew_set_pressure(&b, 2.0f);
    brew_tick(&b, 22000);
    CHECK(brew_tick(&b, 23000) == BREW_ACT_NONE && b.shot == SHOT_IDLE);

    /* Cancel leaves ready, and pressure starts nothing again. */
    uint32_t last_id = b.shot_id;
    brew_begin(&b, 24000);
    CHECK(b.shot == SHOT_READY && b.shot_id != last_id && !b.has_brew);
    CHECK(brew_reset(&b) == BREW_ACT_NONE && b.shot == SHOT_READY);
    brew_cancel(&b);
    CHECK(b.shot == SHOT_IDLE);
    brew_tick(&b, 25000);
    CHECK(brew_tick(&b, 26000) == BREW_ACT_NONE && b.shot == SHOT_IDLE);

    /* Tapping Ready late, with pressure already up, still records the shot. */
    brew_begin(&b, 27000);
    brew_tick(&b, 27100);
    CHECK(brew_tick(&b, 27400) != BREW_ACT_NONE && b.shot == SHOT_RUNNING);
    brew_cancel(&b);
    CHECK(b.shot == SHOT_RUNNING);
    CHECK(brew_begin(&b, 28000) == BREW_ACT_NONE && b.shot == SHOT_RUNNING);
}

static void test_what_can_start(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    CHECK(!brew_can_start(&b) && brew_begin(&b, 0) == BREW_ACT_NONE && b.shot == SHOT_IDLE);
    /* another scale does not count: it is not the one being brewed on */
    brew_set_connected(&b, DEV_TIMEMORE, true);
    CHECK(!brew_can_start(&b));
    brew_set_connected(&b, DEV_BOOKOO, true);
    CHECK(brew_can_start(&b) && brew_wait(&b) == BREW_WAIT_PRESSURE);
    brew_set_mode(&b, BREW_MODE_FILTER);
    CHECK(!brew_can_start(&b));
    brew_set_mode(&b, BREW_MODE_RATIO);
    CHECK(!brew_can_start(&b));
    brew_set_connected(&b, DEV_FELICITA, true);
    CHECK(brew_can_start(&b) && brew_wait(&b) == BREW_WAIT_NONE);
    brew_set_mode(&b, BREW_MODE_FILTER);
    CHECK(brew_can_start(&b) && brew_wait(&b) == BREW_WAIT_WEIGHT);
    /* espresso without the Bookoo starts by hand */
    brew_set_mode(&b, BREW_MODE_ESPRESSO);
    brew_set_connected(&b, DEV_BOOKOO, false);
    CHECK(brew_can_start(&b) && brew_wait(&b) == BREW_WAIT_NONE);
    CHECK(brew_begin(&b, 0) != BREW_ACT_NONE && b.shot == SHOT_RUNNING);
}

static void test_pressure_only_shot_has_no_output(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    float ratio;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_connected(&b, DEV_BOOKOO, true);
    brew_set_dose(&b, true, 18.0f);
    brew_start(&b, 0);
    CHECK(!brew_output_known(&b) && !brew_ratio(&b, &ratio));
    brew_stop(&b, 20000);
    CHECK(!b.has_brew && !brew_output_known(&b) && !brew_ratio(&b, &ratio));
}

static void test_ready_starts_on_weight(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_mode(&b, BREW_MODE_FILTER);
    brew_set_connected(&b, DEV_FELICITA, true);
    brew_set_weight(&b, DEV_FELICITA, 250.0f); /* brewer on the scale, not yet tared */
    CHECK(brew_begin(&b, 0) == BREW_ACT_TARE && b.shot == SHOT_READY);
    CHECK(brew_tick(&b, 100) == BREW_ACT_NONE);
    brew_set_weight(&b, DEV_FELICITA, 0.0f);
    CHECK(brew_tick(&b, 1000) == BREW_ACT_NONE);
    /* lifting the brewer and putting it back is not a pour */
    brew_set_weight(&b, DEV_FELICITA, -250.0f);
    brew_tick(&b, 2000);
    brew_set_weight(&b, DEV_FELICITA, 0.4f);
    brew_tick(&b, 3000);
    CHECK(brew_tick(&b, 4000) == BREW_ACT_NONE && b.shot == SHOT_READY);
    /* a knock that does not last is not one either */
    brew_set_weight(&b, DEV_FELICITA, 5.0f);
    brew_tick(&b, 4100);
    brew_set_weight(&b, DEV_FELICITA, 0.0f);
    CHECK(brew_tick(&b, 4500) == BREW_ACT_NONE && b.shot == SHOT_READY);

    brew_set_weight(&b, DEV_FELICITA, 2.5f);
    CHECK(brew_tick(&b, 5000) == BREW_ACT_NONE);
    brew_set_weight(&b, DEV_FELICITA, 6.0f);
    /* no tare now, which would drop the water already poured; time counts from when it landed */
    CHECK(brew_tick(&b, 5300) == (BREW_ACT_TIMER_RESET | BREW_ACT_TIMER_START));
    CHECK(b.shot == SHOT_RUNNING && brew_elapsed_ms(&b, 5300) == 300);

    /* without taring, the pour is measured from what is already on the scale */
    s.tare_on_start = false;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_mode(&b, BREW_MODE_FILTER);
    brew_set_connected(&b, DEV_FELICITA, true);
    brew_set_weight(&b, DEV_FELICITA, 250.0f);
    CHECK(brew_begin(&b, 0) == BREW_ACT_NONE);
    brew_tick(&b, 100);
    CHECK(brew_tick(&b, 1000) == BREW_ACT_NONE && b.shot == SHOT_READY);
    brew_set_weight(&b, DEV_FELICITA, 253.0f);
    brew_tick(&b, 1100);
    CHECK(brew_tick(&b, 1400) != BREW_ACT_NONE && b.shot == SHOT_RUNNING);

    /* a scale that drops out ends ready, as its first reading back would look like a pour */
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_mode(&b, BREW_MODE_FILTER);
    brew_set_connected(&b, DEV_FELICITA, true);
    brew_begin(&b, 0);
    brew_set_connected(&b, DEV_FELICITA, false);
    CHECK(b.shot == SHOT_IDLE);

    /* switched off in settings: starts by hand */
    s.auto_start = false;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_mode(&b, BREW_MODE_FILTER);
    brew_set_connected(&b, DEV_FELICITA, true);
    brew_begin(&b, 0);
    CHECK(b.shot == SHOT_RUNNING);
}

static void test_auto_start_disabled_and_no_pressure_device(void)
{
    brew_settings_t s = defaults();
    s.auto_start = false;
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_connected(&b, DEV_BOOKOO, true);
    brew_set_pressure(&b, 5.0f);
    brew_tick(&b, 0);
    CHECK(brew_tick(&b, 5000) == BREW_ACT_NONE);
    brew_begin(&b, 6000); /* nothing to wait for, so the button starts the shot */
    CHECK(b.shot == SHOT_RUNNING);

    s.auto_start = true;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_pressure(&b, 5.0f);
    brew_tick(&b, 0);
    CHECK(brew_tick(&b, 5000) == BREW_ACT_NONE);
}

static void test_ratio_and_dose_source(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    float ratio = 0;
    CHECK(!brew_ratio(&b, &ratio));

    brew_set_connected(&b, DEV_FELICITA, true);
    brew_set_weight(&b, DEV_FELICITA, 17.5f);
    CHECK(brew_dose_source(&b) == DEV_FELICITA);

    brew_set_connected(&b, DEV_TIMEMORE, true);
    brew_set_weight(&b, DEV_TIMEMORE, 18.0f);
    CHECK(brew_dose_source(&b) == DEV_TIMEMORE);
    brew_register_dose(&b);
    CHECK(b.has_dose && NEAR(b.dose_g, 18.0f));

    brew_set_weight(&b, DEV_FELICITA, 27.0f);
    CHECK(brew_ratio(&b, &ratio) && NEAR(ratio, 1.5f));

    brew_register_brew(&b);
    brew_set_weight(&b, DEV_FELICITA, 40.0f);
    CHECK(brew_ratio(&b, &ratio) && NEAR(ratio, 1.5f));

    brew_set_dose(&b, true, 20.0f);
    CHECK(brew_ratio(&b, &ratio) && NEAR(ratio, 27.0f / 20.0f));
    brew_set_dose(&b, false, 0);
    CHECK(!brew_ratio(&b, &ratio));
}

static void test_flow_rate(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_connected(&b, DEV_FELICITA, true);
    CHECK(brew_flow_g_s(&b, 0) == 0);
    /* 4 g/s, read ten times a second */
    for (int i = 0; i <= 30; i++) {
        brew_set_weight_at(&b, DEV_FELICITA, i * 0.4f, i * 100);
    }
    CHECK(NEAR(brew_flow_g_s(&b, 3000), 4.0f));
    /* other scales do not feed the brew scale's flow */
    brew_set_weight_at(&b, DEV_TIMEMORE, 500.0f, 3050);
    CHECK(NEAR(brew_flow_g_s(&b, 3050), 4.0f));
    /* a cup lifted off reads as no flow, not negative flow */
    brew_set_weight_at(&b, DEV_FELICITA, 0.0f, 3100);
    CHECK(brew_flow_g_s(&b, 3100) == 0);
    /* a scale that stopped reporting gives no flow */
    CHECK(brew_flow_g_s(&b, 6000) == 0);
    /* switching the brew scale starts the flow afresh */
    brew_set_brew_scale(&b, DEV_TIMEMORE);
    CHECK(b.flow_count == 0);
}

static void test_ratio_mode_is_a_stopwatch(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    float ratio;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_connected(&b, DEV_FELICITA, true);
    brew_set_connected(&b, DEV_BOOKOO, true);
    brew_set_dose(&b, true, 15.0f);
    brew_set_mode(&b, BREW_MODE_RATIO);

    /* Start neither waits nor tares, and pressure does not stop it. */
    CHECK(brew_begin(&b, 10000) == (BREW_ACT_TIMER_RESET | BREW_ACT_TIMER_START));
    CHECK(b.shot == SHOT_RUNNING && brew_elapsed_ms(&b, 12000) == 2000);
    brew_set_pressure(&b, 9.0f);
    brew_tick(&b, 20000);
    brew_set_pressure(&b, 0.0f);
    brew_tick(&b, 30000);
    CHECK(brew_tick(&b, 40000) == BREW_ACT_NONE && b.shot == SHOT_RUNNING);

    /* Stop freezes the time but not the weight or ratio. */
    CHECK(brew_stop(&b, 50000) == BREW_ACT_TIMER_STOP && b.shot == SHOT_PAUSED);
    CHECK(brew_elapsed_ms(&b, 90000) == 40000);
    brew_set_weight(&b, DEV_FELICITA, 45.0f);
    CHECK(NEAR(brew_output_g(&b), 45.0f) && brew_ratio(&b, &ratio) && NEAR(ratio, 3.0f));

    /* An accidental stop costs nothing: the time carries on as if it had not happened. */
    CHECK(brew_resume(&b) == BREW_ACT_TIMER_START && b.shot == SHOT_RUNNING);
    CHECK(brew_elapsed_ms(&b, 55000) == 45000);

    /* Finishing keeps the dose, and works without the scale; the menu's reset clears the dose too. */
    brew_stop(&b, 60000);
    brew_set_connected(&b, DEV_FELICITA, false);
    CHECK(brew_finish(&b) == BREW_ACT_TIMER_RESET && b.shot == SHOT_IDLE && b.has_dose);
    CHECK(brew_reset(&b) == BREW_ACT_TIMER_RESET && !b.has_dose);
}

static void test_filter_ignores_pressure(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_mode(&b, BREW_MODE_FILTER);
    brew_set_connected(&b, DEV_BOOKOO, true);
    brew_set_connected(&b, DEV_FELICITA, true);
    brew_begin(&b, 0);
    brew_set_pressure(&b, 5.0f);
    brew_tick(&b, 0);
    CHECK(brew_tick(&b, 5000) == BREW_ACT_NONE && b.shot == SHOT_READY);
    brew_start(&b, 6000);
    brew_set_pressure(&b, 0.0f);
    CHECK(brew_tick(&b, 20000) == BREW_ACT_NONE && b.shot == SHOT_RUNNING);
}

static void test_reset(void)
{
    brew_settings_t s = defaults();
    brew_t b;
    brew_init(&b, &s, DEV_FELICITA);
    brew_set_connected(&b, DEV_FELICITA, true);
    brew_set_weight(&b, DEV_FELICITA, 18.0f);
    brew_register_dose(&b);
    brew_start(&b, 0);
    CHECK(brew_reset(&b) == BREW_ACT_NONE);
    CHECK(b.shot == SHOT_RUNNING && b.has_dose);

    brew_stop(&b, 25000);
    brew_finish(&b);
    uint32_t shot_id = b.shot_id;
    CHECK(brew_reset(&b) == BREW_ACT_TIMER_RESET);
    CHECK(b.shot == SHOT_IDLE && !b.has_dose && !b.has_brew);
    CHECK(b.shot_id == shot_id + 1);
    CHECK(brew_elapsed_ms(&b, 30000) == 0);
}

static void test_time_zone(void)
{
    struct tm t = {.tm_year = 126, .tm_mon = 11, .tm_mday = 20, .tm_hour = 13, .tm_min = 5, .tm_sec = 9};
    CHECK(rtc_utc_to_epoch(&t) == 1797771909);
    struct tm epoch = {.tm_year = 70, .tm_mday = 1};
    CHECK(rtc_utc_to_epoch(&epoch) == 0);
    struct tm leap = {.tm_year = 124, .tm_mon = 1, .tm_mday = 29};
    CHECK(rtc_utc_to_epoch(&leap) == 1709164800);

    char buf[16];
    tz_posix_string(480, buf, sizeof buf);
    CHECK(strcmp(buf, "UTC-8") == 0);
    tz_posix_string(330, buf, sizeof buf);
    CHECK(strcmp(buf, "UTC-5:30") == 0);
    tz_posix_string(-210, buf, sizeof buf);
    CHECK(strcmp(buf, "UTC+3:30") == 0);
    tz_posix_string(0, buf, sizeof buf);
    CHECK(strcmp(buf, "UTC+0") == 0);
    tz_describe(480, buf, sizeof buf);
    CHECK(strcmp(buf, "UTC+8:00") == 0);
    tz_describe(-210, buf, sizeof buf);
    CHECK(strcmp(buf, "UTC-3:30") == 0);
}

static void test_rtc_regs(void)
{
    struct tm in = {.tm_sec = 59, .tm_min = 7, .tm_hour = 23, .tm_mday = 20, .tm_wday = 0, .tm_mon = 11, .tm_year = 126};
    uint8_t regs[RTC_TIME_REG_COUNT];
    rtc_tm_to_regs(&in, regs);
    const uint8_t expected[RTC_TIME_REG_COUNT] = {0x59, 0x07, 0x23, 0x20, 0x00, 0x12, 0x26};
    CHECK(memcmp(regs, expected, sizeof expected) == 0);

    struct tm out;
    CHECK(rtc_regs_to_tm(regs, &out));
    CHECK(out.tm_sec == 59 && out.tm_min == 7 && out.tm_hour == 23);
    CHECK(out.tm_mday == 20 && out.tm_mon == 11 && out.tm_year == 126);

    regs[0] |= 0x80;
    CHECK(!rtc_regs_to_tm(regs, &out));
    CHECK(out.tm_sec == 59);
}

static char s_out[8192];
static size_t s_out_len;
static int s_out_pieces;

static void collect(void *ctx, const char *text, size_t len)
{
    (void)ctx;
    memcpy(s_out + s_out_len, text, len);
    s_out_len += len;
    s_out[s_out_len] = '\0';
    s_out_pieces++;
}

static void reset_out(api_writer_t *w)
{
    s_out_len = 0;
    s_out[0] = '\0';
    s_out_pieces = 0;
    api_writer_init(w, collect, NULL);
}

static void test_api_live(void)
{
    brew_t b;
    brew_init(&b, &(brew_settings_t){0}, DEV_FELICITA);
    api_writer_t w;
    reset_out(&w);
    api_live_t live = {.brew = &b, .now_utc = 0, .utc_offset_min = 480};
    api_write_live(&w, &live);
    CHECK(strstr(s_out, "\"time\":null,\"time_local\":null") != NULL);
    CHECK(strstr(s_out, "\"shot\":{\"state\":\"idle\",\"elapsed_s\":null}") != NULL);
    CHECK(strstr(s_out, "\"pressure_bar\":null") != NULL);
    CHECK(strstr(s_out, "\"weight_g\":null") != NULL);
    CHECK(strstr(s_out, "\"ratio\":null") != NULL);
    CHECK(strstr(s_out, "\"brew_scale\":\"felicita_arc\"") != NULL);

    b.connected[DEV_BOOKOO] = true;
    b.pressure_bar = 9.126f;
    b.connected[DEV_FELICITA] = true;
    b.weight_g[DEV_FELICITA] = 36.0f;
    b.battery_pct[DEV_FELICITA] = 80;
    brew_set_dose(&b, true, 18.0f);
    b.shot = SHOT_READY;
    reset_out(&w);
    api_write_live(&w, &live);
    CHECK(strstr(s_out, "\"state\":\"ready\",\"elapsed_s\":null") != NULL);
    b.shot = SHOT_PAUSED;
    live.elapsed_ms = 25400;
    live.now_utc = 1797771909;
    reset_out(&w);
    api_write_live(&w, &live);
    CHECK(strstr(s_out, "\"time\":1797771909,\"time_local\":\"2026-12-20T21:05:09+08:00\"") != NULL);
    CHECK(strstr(s_out, "\"state\":\"paused\",\"elapsed_s\":25.4") != NULL);
    CHECK(strstr(s_out, "\"pressure_bar\":9.13") != NULL);
    CHECK(strstr(s_out, "\"mode\":\"espresso\"") != NULL);
    CHECK(strstr(s_out, "\"dose_g\":18.0") != NULL);
    CHECK(strstr(s_out, "\"output_g\":36.0") != NULL);
    CHECK(strstr(s_out, "\"ratio\":2.00") != NULL);
    CHECK(strstr(s_out, "{\"id\":\"felicita_arc\",\"name\":\"Felicita Arc\",\"scale\":true,\"connected\":true,\"battery_pct\":80}") != NULL);
    CHECK(strstr(s_out, "{\"id\":\"timemore_basic3_link\",\"name\":\"Basic 3 Link\",\"scale\":true,\"connected\":false,\"battery_pct\":null}") != NULL);
    CHECK(s_out[s_out_len - 2] == '}');
}

static void test_api_shots(void)
{
    history_t h;
    history_init(&h);
    brew_record_t r = {0};
    r.started_at = 1797771909;
    r.duration_ds = 284;
    r.legacy_bean_dg = HISTORY_NO_WEIGHT;
    r.dose_dg = 180;
    r.output_dg = 360;
    r.peak_line_d = 93;
    r.pressure_offset_dbar = 4;
    r.brew_scale = DEV_TIMEMORE;
    r.sample_count = HISTORY_SAMPLES;
    for (int i = 0; i < HISTORY_SAMPLES; i++) {
        r.line_d[i] = 90;
        r.weight_dg[i] = (int16_t)(i * 4);
    }
    history_push(&h, &r);
    history_push(&h, &r);

    api_writer_t w;
    reset_out(&w);
    api_write_shots(&w, &h, -210);
    CHECK(s_out_pieces > 1); /* streamed in pieces, not one big buffer */
    CHECK(strncmp(s_out, "{\"shots\":[{\"number\":2,", 22) == 0);
    CHECK(strstr(s_out, "\"started_at_local\":\"2026-12-20T09:35:09-03:30\"") != NULL);
    CHECK(strstr(s_out, "\"mode\":\"espresso\"") != NULL);
    CHECK(strstr(s_out, "\"dose_g\":18.0,\"output_g\":36.0,\"ratio\":2.00") != NULL);
    CHECK(strstr(s_out, "\"peak_pressure_bar\":9.3") != NULL && strstr(s_out, "\"pressure_bar\":[9.0,") != NULL);
    CHECK(strstr(s_out, "\"pressure_offset_bar\":0.4,") != NULL);
    CHECK(strstr(s_out, "brew_scale") == NULL); /* scales swap mid-flow, so shots do not name one */
    CHECK(strstr(s_out, "\"weight_g\":[0.0,0.4,0.8,") != NULL);
    CHECK(strstr(s_out, "35.6]}") != NULL);
    CHECK(strcmp(s_out + s_out_len - 3, "]}\n") == 0);

    r.mode = BREW_MODE_FILTER;
    r.peak_line_d = 52;
    history_push(&h, &r);
    reset_out(&w);
    api_write_shots(&w, &h, 0);
    CHECK(strstr(s_out, "\"mode\":\"filter\"") != NULL);
    CHECK(strstr(s_out, "\"peak_flow_g_s\":5.2") != NULL && strstr(s_out, "\"flow_g_s\":[9.0,") != NULL);
    CHECK(strncmp(s_out, "{\"shots\":[{\"number\":3,", 22) == 0);
    CHECK(strstr(s_out, "\"peak_flow_g_s\":5.2,\"sample_interval_s\"") != NULL); /* no offset on filter */
    reset_out(&w);
    api_write_shots_csv(&w, &h, 480);
    CHECK(strstr(s_out, ",filter,28.4,18.0,36.0,2.00,,,5.2\r\n") != NULL);
    history_remove(&h, 3);

    /* Ratio shots have neither pressure nor flow, and an unknown weight is null, not zero. */
    history_t ratio_only;
    history_init(&ratio_only);
    r.mode = BREW_MODE_RATIO;
    r.sample_count = 2;
    r.weight_dg[1] = HISTORY_NO_WEIGHT;
    history_push(&ratio_only, &r);
    reset_out(&w);
    api_write_shots(&w, &ratio_only, 0);
    CHECK(strstr(s_out, "\"mode\":\"ratio\"") != NULL);
    CHECK(strstr(s_out, "\"ratio\":2.00,\"sample_interval_s\":1,\"weight_g\":[0.0,null]}") != NULL);
    CHECK(strstr(s_out, "pressure") == NULL && strstr(s_out, "flow") == NULL && strstr(s_out, "peak") == NULL);
    reset_out(&w);
    api_write_shots_csv(&w, &ratio_only, 480);
    CHECK(strstr(s_out, ",ratio,28.4,18.0,36.0,2.00,,,\r\n") != NULL);

    reset_out(&w);
    api_write_shots_csv(&w, &h, 480);
    CHECK(strncmp(s_out, "number,started_at_local,", 24) == 0);
    CHECK(strstr(s_out, "\r\n2,2026-12-20T21:05:09+08:00,espresso,28.4,18.0,36.0,2.00,9.3,0.4,\r\n") != NULL);
}

static void test_history_keeps_newest_five(void)
{
    history_t h;
    history_init(&h);
    brew_record_t record = {0};
    for (int i = 1; i <= 6; i++) {
        record.output_dg = (int16_t)(i * 100);
        history_push(&h, &record);
    }
    CHECK(h.count == HISTORY_SIZE);
    CHECK(h.records[0].shot_number == 6 && h.records[0].output_dg == 600);
    CHECK(h.records[4].shot_number == 2 && h.records[4].output_dg == 200);

    CHECK(history_remove(&h, 4));
    CHECK(h.count == 4);
    CHECK(h.records[1].shot_number == 5 && h.records[2].shot_number == 3 && h.records[3].shot_number == 2);
    CHECK(!history_remove(&h, 4));
    CHECK(history_remove(&h, 6) && h.records[0].shot_number == 5);
    history_push(&h, &record);
    CHECK(h.records[0].shot_number == 7);

    history_clear(&h);
    CHECK(h.count == 0);
    history_push(&h, &record);
    CHECK(h.count == 1 && h.records[0].shot_number == 8);
}

static void test_recorder(void)
{
    shot_recorder_t r;
    brew_record_t out;
    recorder_begin(&r, 1797724800, DEV_FELICITA, BREW_MODE_ESPRESSO, -0.3f);
    recorder_sample(&r, 0, 0.5f, 0.0f);
    recorder_sample(&r, 400, 2.0f, 0.1f);
    recorder_sample(&r, 3100, 9.3f, 4.2f);
    recorder_sample(&r, 95000, 3.0f, 40.0f);
    CHECK(r.record.sample_count == 4);
    CHECK(r.record.line_d[0] == 5);
    CHECK(r.record.line_d[2] == 93 && r.record.weight_dg[2] == 42);
    CHECK(recorder_finish(&r, 28400, &out));
    CHECK(out.duration_ds == 284 && out.peak_line_d == 93);
    CHECK(out.pressure_offset_dbar == -3);
    CHECK(out.started_at == 1797724800 && out.dose_dg == HISTORY_NO_WEIGHT && out.mode == BREW_MODE_ESPRESSO);

    recorder_begin(&r, 0, DEV_FELICITA, BREW_MODE_FILTER, 0.5f);
    recorder_sample(&r, 0, 1.0f, NAN);
    CHECK(r.record.weight_dg[0] == HISTORY_NO_WEIGHT);
    CHECK(r.record.pressure_offset_dbar == 0);
    CHECK(!recorder_finish(&r, 4000, &out));
    CHECK(history_grams_to_dg(true, 18.04f) == 180);
    CHECK(history_grams_to_dg(false, 18.0f) == HISTORY_NO_WEIGHT);
}

int main(void)
{
    test_api_live();
    test_api_shots();
    test_history_keeps_newest_five();
    test_recorder();
    test_rtc_regs();
    test_time_zone();
    test_reset();
    test_bookoo();
    test_felicita();
    test_timemore();
    test_auto_start_and_stop();
    test_paused_shot_waits_for_resume_or_finish();
    test_pressure_offset();
    test_nothing_starts_after_finish();
    test_what_can_start();
    test_pressure_only_shot_has_no_output();
    test_ready_starts_on_weight();
    test_auto_start_disabled_and_no_pressure_device();
    test_ratio_and_dose_source();
    test_flow_rate();
    test_filter_ignores_pressure();
    test_ratio_mode_is_a_stopwatch();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("all host tests passed\n");
    return 0;
}
