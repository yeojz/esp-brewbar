#include "rtc_regs.h"

#include <stdio.h>
#include <stdlib.h>

#include <string.h>

#define OSCILLATOR_STOPPED 0x80

static int from_bcd(uint8_t v)
{
    return (v >> 4) * 10 + (v & 0x0f);
}

static uint8_t to_bcd(int v)
{
    return (uint8_t)(((v / 10) << 4) | (v % 10));
}

bool rtc_regs_to_tm(const uint8_t regs[RTC_TIME_REG_COUNT], struct tm *out)
{
    memset(out, 0, sizeof(*out));
    out->tm_sec = from_bcd(regs[0] & 0x7f);
    out->tm_min = from_bcd(regs[1] & 0x7f);
    out->tm_hour = from_bcd(regs[2] & 0x3f);
    out->tm_mday = from_bcd(regs[3] & 0x3f);
    out->tm_wday = regs[4] & 0x07;
    out->tm_mon = from_bcd(regs[5] & 0x1f) - 1;
    out->tm_year = from_bcd(regs[6]) + 100;
    return (regs[0] & OSCILLATOR_STOPPED) == 0;
}

void rtc_tm_to_regs(const struct tm *in, uint8_t regs[RTC_TIME_REG_COUNT])
{
    regs[0] = to_bcd(in->tm_sec);
    regs[1] = to_bcd(in->tm_min);
    regs[2] = to_bcd(in->tm_hour);
    regs[3] = to_bcd(in->tm_mday);
    regs[4] = (uint8_t)in->tm_wday;
    regs[5] = to_bcd(in->tm_mon + 1);
    regs[6] = to_bcd(in->tm_year - 100);
}

int64_t rtc_utc_to_epoch(const struct tm *utc)
{
    /* Days from civil date, after Howard Hinnant's algorithm; months are 0-based in struct tm. */
    int64_t y = (int64_t)utc->tm_year + 1900;
    int64_t m = utc->tm_mon + 1;
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + utc->tm_mday - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + doe - 719468;
    return days * 86400 + utc->tm_hour * 3600 + utc->tm_min * 60 + utc->tm_sec;
}

void tz_posix_string(int offset_min, char *buf, size_t cap)
{
    /* POSIX counts west of UTC as positive, so the sign is the reverse of the usual UTC+8 form. */
    int west = -offset_min;
    int a = abs(west);
    if (a % 60 == 0) {
        snprintf(buf, cap, "UTC%c%d", west < 0 ? '-' : '+', a / 60);
    } else {
        snprintf(buf, cap, "UTC%c%d:%02d", west < 0 ? '-' : '+', a / 60, a % 60);
    }
}

void tz_describe(int offset_min, char *buf, size_t cap)
{
    int a = abs(offset_min);
    snprintf(buf, cap, "UTC%c%d:%02d", offset_min < 0 ? '-' : '+', a / 60, a % 60);
}
