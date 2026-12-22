#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool has_weight;
    float weight_g;
    bool has_battery;
    int battery_pct;
} scale_frame_t;

/* Bookoo espresso monitor: 10-byte notification, pressure in hundredths of a bar at bytes 4-5, battery percent at byte 6. */
bool bookoo_parse(const uint8_t *buf, size_t len, float *bar_out, int *battery_pct_out);
extern const uint8_t BOOKOO_CMD_STREAM_ON[7];

/* Felicita: 18-byte ASCII status, sign at byte 2, digits at bytes 3-8 in hundredths of a gram. */
bool felicita_parse(const uint8_t *buf, size_t len, scale_frame_t *out);
#define FELICITA_CMD_TARE 0x54
#define FELICITA_CMD_TIMER_START 0x52
#define FELICITA_CMD_TIMER_STOP 0x53
#define FELICITA_CMD_TIMER_RESET 0x43

/* Timemore Basic 3: frames of A5 5A op cmd lenHi lenLo data... crcHi crcLo. */
bool timemore_parse(const uint8_t *buf, size_t len, scale_frame_t *out);
size_t timemore_build(uint8_t opcode, uint8_t cmd_id, const uint8_t *payload, size_t payload_len,
                      uint8_t *out, size_t out_cap);
uint16_t crc16_ibm(const uint8_t *buf, size_t len);
