#pragma once

#include <stdbool.h>
#include <stdint.h>

#define DISPLAY_MIN_BRIGHTNESS_PCT 10
#define DISPLAY_STANDBY_BRIGHTNESS_PCT 20

/* Loads the saved brightness and rotation and applies them. Call with the display lock held. */
void display_init(void);

uint8_t display_brightness_pct(void);
/* Quarter turns clockwise: 0 to 3. */
uint8_t display_rotation(void);

/* Applies at once; save stores the current values so they survive a restart. */
void display_set_brightness(uint8_t pct);
void display_set_rotation(uint8_t quarter_turns);
void display_save(void);

/* Standby dims the screen to the lower of the standby level and the chosen brightness. */
void display_set_standby(bool standby);
