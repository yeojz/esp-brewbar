#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "device_id.h"

typedef struct {
    const char *label;
    const char *key; /* stable lower-case id used by the API */
    const char *short_label;
    uint16_t service_uuid;
    uint16_t notify_uuid;
    uint16_t write_uuid;
    bool write_without_response;
    bool is_scale;
    bool (*name_matches)(const char *lower_name);
    /* Also recognise an advert that lists the service but carries no known name (Black Mirror Basic 3 sends no name). */
    bool match_advertised_service;
    /* The scale only streams weight on an encrypted, bonded link. */
    bool requires_encryption;
} device_desc_t;

typedef enum {
    SCALE_CMD_TARE,
    SCALE_CMD_TIMER_RESET,
    SCALE_CMD_TIMER_START,
    SCALE_CMD_TIMER_STOP,
} scale_cmd_t;

const device_desc_t *device_desc(device_id_t dev);

/* Returns the frame length, or 0 when the device has no such command. */
size_t device_scale_cmd(device_id_t dev, scale_cmd_t cmd, uint8_t *out, size_t cap);

/* Command telling the device to drop its stored pairing; returns 0 when the device has none. */
size_t device_forget_pairing_cmd(device_id_t dev, uint8_t *out, size_t cap);
bool device_can_forget_pairing(device_id_t dev);

/* Commands sent once after subscribing, one per step; returns 0 when there are no more steps. */
size_t device_init_cmd(device_id_t dev, unsigned step, uint8_t *out, size_t cap);
