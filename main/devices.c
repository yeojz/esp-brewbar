#include "devices.h"

#include <string.h>

#include "protocol.h"

static bool bookoo_matches(const char *name)
{
    return strstr(name, "bookoo_em") != NULL;
}

static bool felicita_matches(const char *name)
{
    return strstr(name, "felicita") != NULL;
}

static bool timemore_basic_matches(const char *name)
{
    return strstr(name, "basic3") != NULL || strstr(name, "basic 3") != NULL ||
           (strstr(name, "timemore") != NULL && strstr(name, "basic") != NULL);
}

static const device_desc_t DESCS[DEV_COUNT] = {
    [DEV_BOOKOO] = {
        .label = "Bookoo EM",
        .key = "bookoo_em",
        .short_label = "EM",
        .service_uuid = 0x0FFF,
        .notify_uuid = 0xFF02,
        .write_uuid = 0xFF01,
        .write_without_response = false,
        .is_scale = false,
        .name_matches = bookoo_matches,
    },
    [DEV_FELICITA] = {
        .label = "Felicita Arc",
        .key = "felicita_arc",
        .short_label = "Arc",
        .service_uuid = 0xFFE0,
        .notify_uuid = 0xFFE1,
        .write_uuid = 0xFFE1,
        .write_without_response = false,
        .is_scale = true,
        .name_matches = felicita_matches,
    },
    [DEV_TIMEMORE] = {
        .label = "Basic 3 Link",
        .key = "timemore_basic3_link",
        .short_label = "B3L",
        .service_uuid = 0xFFF0,
        .notify_uuid = 0xFFF1,
        .write_uuid = 0xFFF2,
        .write_without_response = true,
        .is_scale = true,
        .name_matches = timemore_basic_matches,
        .match_advertised_service = true,
        .requires_encryption = true,
    },
};

const device_desc_t *device_desc(device_id_t dev)
{
    return &DESCS[dev];
}

static size_t one_byte(uint8_t value, uint8_t *out, size_t cap)
{
    if (cap < 1) {
        return 0;
    }
    out[0] = value;
    return 1;
}

#define TIMEMORE_OP_READ 0x02
#define TIMEMORE_OP_WRITE 0x03
#define TIMEMORE_CMD_BATTERY 0x05
#define TIMEMORE_CMD_TIMER 0x02
#define TIMEMORE_CMD_UNIT 0x06
#define TIMEMORE_CMD_MODE 0x08
#define TIMEMORE_CMD_TARE 0x0d
#define TIMEMORE_CMD_FORGET_PAIRING 0x1a

size_t device_scale_cmd(device_id_t dev, scale_cmd_t cmd, uint8_t *out, size_t cap)
{
    if (dev == DEV_FELICITA) {
        switch (cmd) {
        case SCALE_CMD_TARE:
            return one_byte(FELICITA_CMD_TARE, out, cap);
        case SCALE_CMD_TIMER_RESET:
            return one_byte(FELICITA_CMD_TIMER_RESET, out, cap);
        case SCALE_CMD_TIMER_START:
            return one_byte(FELICITA_CMD_TIMER_START, out, cap);
        case SCALE_CMD_TIMER_STOP:
            return one_byte(FELICITA_CMD_TIMER_STOP, out, cap);
        }
    }
    if (dev == DEV_TIMEMORE) {
        uint8_t timer_state;
        switch (cmd) {
        case SCALE_CMD_TARE:
            return timemore_build(TIMEMORE_OP_WRITE, TIMEMORE_CMD_TARE, NULL, 0, out, cap);
        case SCALE_CMD_TIMER_START:
            timer_state = 0x01;
            break;
        case SCALE_CMD_TIMER_STOP:
            timer_state = 0x02;
            break;
        case SCALE_CMD_TIMER_RESET:
            timer_state = 0x03;
            break;
        default:
            return 0;
        }
        return timemore_build(TIMEMORE_OP_WRITE, TIMEMORE_CMD_TIMER, &timer_state, 1, out, cap);
    }
    return 0;
}

bool device_can_forget_pairing(device_id_t dev)
{
    return dev == DEV_TIMEMORE;
}

size_t device_forget_pairing_cmd(device_id_t dev, uint8_t *out, size_t cap)
{
    if (!device_can_forget_pairing(dev)) {
        return 0;
    }
    return timemore_build(TIMEMORE_OP_WRITE, TIMEMORE_CMD_FORGET_PAIRING, NULL, 0, out, cap);
}

size_t device_init_cmd(device_id_t dev, unsigned step, uint8_t *out, size_t cap)
{
    if (dev == DEV_BOOKOO && step == 0) {
        if (cap < sizeof BOOKOO_CMD_STREAM_ON) {
            return 0;
        }
        memcpy(out, BOOKOO_CMD_STREAM_ON, sizeof BOOKOO_CMD_STREAM_ON);
        return sizeof BOOKOO_CMD_STREAM_ON;
    }
    if (dev == DEV_TIMEMORE && step == 0) {
        const uint8_t grams = 0x00;
        return timemore_build(TIMEMORE_OP_WRITE, TIMEMORE_CMD_UNIT, &grams, 1, out, cap);
    }
    if (dev == DEV_TIMEMORE && step == 1) {
        const uint8_t standard_mode[2] = {0x01, 0x00};
        return timemore_build(TIMEMORE_OP_WRITE, TIMEMORE_CMD_MODE, standard_mode, 2, out, cap);
    }
    if (dev == DEV_TIMEMORE && step == 2) {
        return timemore_build(TIMEMORE_OP_READ, TIMEMORE_CMD_BATTERY, NULL, 0, out, cap);
    }
    return 0;
}
