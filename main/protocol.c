#include "protocol.h"

const uint8_t BOOKOO_CMD_STREAM_ON[7] = {0x02, 0x0c, 0x01, 0x00, 0x00, 0x00, 0x0f};

#define FELICITA_BATTERY_MIN 129
#define FELICITA_BATTERY_MAX 158

static int clamp_pct(int pct)
{
    if (pct < 0) {
        return 0;
    }
    if (pct > 100) {
        return 100;
    }
    return pct;
}

bool bookoo_parse(const uint8_t *buf, size_t len, float *bar_out, int *battery_pct_out)
{
    if (len != 10) {
        return false;
    }
    /* Signed so a slightly negative reading near zero does not wrap to 655 bar. */
    int16_t hundredths = (int16_t)((buf[4] << 8) | buf[5]);
    *bar_out = hundredths / 100.0f;
    *battery_pct_out = clamp_pct(buf[6]);
    return true;
}

bool felicita_parse(const uint8_t *buf, size_t len, scale_frame_t *out)
{
    if (len != 18) {
        return false;
    }
    int32_t hundredths = 0;
    for (size_t i = 3; i <= 8; i++) {
        if (buf[i] < '0' || buf[i] > '9') {
            return false;
        }
        hundredths = hundredths * 10 + (buf[i] - '0');
    }
    if (buf[2] == '-') {
        hundredths = -hundredths;
    }
    out->has_weight = true;
    out->weight_g = hundredths / 100.0f;
    out->has_battery = true;
    out->battery_pct = clamp_pct(((int)buf[15] - FELICITA_BATTERY_MIN) * 100 /
                                 (FELICITA_BATTERY_MAX - FELICITA_BATTERY_MIN));
    return true;
}

uint16_t crc16_ibm(const uint8_t *buf, size_t len)
{
    uint16_t crc = 0xffff;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xa001) : (uint16_t)(crc >> 1);
        }
    }
    return crc;
}

size_t timemore_build(uint8_t opcode, uint8_t cmd_id, const uint8_t *payload, size_t payload_len,
                      uint8_t *out, size_t out_cap)
{
    size_t frame_len = 8 + payload_len;
    if (frame_len > out_cap) {
        return 0;
    }
    out[0] = 0xa5;
    out[1] = 0x5a;
    out[2] = opcode;
    out[3] = cmd_id;
    out[4] = (uint8_t)(payload_len >> 8);
    out[5] = (uint8_t)payload_len;
    for (size_t i = 0; i < payload_len; i++) {
        out[6 + i] = payload[i];
    }
    uint16_t crc = crc16_ibm(out, 6 + payload_len);
    out[6 + payload_len] = (uint8_t)(crc >> 8);
    out[7 + payload_len] = (uint8_t)crc;
    return frame_len;
}

#define TIMEMORE_CMD_WEIGHT 0x01
#define TIMEMORE_CMD_BATTERY 0x05

bool timemore_parse(const uint8_t *buf, size_t len, scale_frame_t *out)
{
    bool found = false;
    size_t offset = 0;
    while (len >= 8 && offset <= len - 8) {
        if (buf[offset] != 0xa5 || buf[offset + 1] != 0x5a) {
            offset++;
            continue;
        }
        uint8_t opcode = buf[offset + 2];
        uint8_t cmd_id = buf[offset + 3];
        size_t data_len = ((size_t)buf[offset + 4] << 8) | buf[offset + 5];
        if (data_len > len - (offset + 6)) {
            break;
        }
        const uint8_t *frame = &buf[offset + 6];
        if (opcode == 0x01 || opcode == 0x02) {
            if (cmd_id == TIMEMORE_CMD_WEIGHT && data_len >= 8) {
                int32_t tenths = (int32_t)(((uint32_t)frame[0] << 24) | ((uint32_t)frame[1] << 16) |
                                           ((uint32_t)frame[2] << 8) | frame[3]);
                out->has_weight = true;
                out->weight_g = tenths / 10.0f;
                found = true;
            } else if (cmd_id == TIMEMORE_CMD_BATTERY && data_len >= 2) {
                out->has_battery = true;
                out->battery_pct = clamp_pct(frame[1]);
                found = true;
            }
        }
        size_t step = 6 + data_len + 2;
        offset += step > 8 ? step : 8;
    }
    return found;
}
