#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* PCF85063 time registers 0x04 (seconds) to 0x0A (years), in order. */
#define RTC_TIME_REG_COUNT 7

/* Returns false when the oscillator-stop flag is set, meaning the stored time cannot be trusted. */
bool rtc_regs_to_tm(const uint8_t regs[RTC_TIME_REG_COUNT], struct tm *out);
void rtc_tm_to_regs(const struct tm *in, uint8_t regs[RTC_TIME_REG_COUNT]);

/* Seconds since 1970 for a broken-down UTC time; independent of the TZ setting. */
int64_t rtc_utc_to_epoch(const struct tm *utc);

#define TZ_MIN_OFFSET_MIN (-12 * 60)
#define TZ_MAX_OFFSET_MIN (14 * 60)

/* POSIX TZ string for a fixed offset east of UTC, e.g. 480 gives "UTC-8" and 330 gives "UTC-5:30". */
void tz_posix_string(int offset_min, char *buf, size_t cap);
/* Readable form, e.g. "UTC+8:00" or "UTC-3:30". */
void tz_describe(int offset_min, char *buf, size_t cap);
