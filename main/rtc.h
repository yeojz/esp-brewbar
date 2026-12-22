#pragma once

#include <stdbool.h>
#include <time.h>

#include "esp_err.h"

/*
 * The system clock runs in UTC and the board's PCF85063 clock chip stores UTC.
 * Local time comes from the saved time zone offset, through localtime_r.
 */

/* Applies the saved time zone and loads the time from the clock chip into the system clock. */
esp_err_t rtc_start(void);

/* True once the time has been set, by hand or from the internet, and the chip kept running since. */
bool rtc_time_valid(void);

/* Sets the clock chip and the system clock from a local time. */
esp_err_t rtc_set_local(const struct tm *local);

/* Stores the system clock in the clock chip after the system clock was set elsewhere, such as by SNTP. */
esp_err_t rtc_store_system_time(void);

/* Minutes east of UTC, e.g. 480 for UTC+8. */
int rtc_utc_offset_min(void);
void rtc_set_utc_offset_min(int offset_min);
