#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "device_id.h"
#include "host/ble_hs.h"

typedef enum {
    LINK_OFF = 0,
    LINK_SEARCHING,
    LINK_CONNECTING,
    LINK_READY,
} link_state_t;

/* Called from the BLE host task. */
typedef struct {
    void (*on_state)(device_id_t dev, link_state_t state);
    void (*on_notify)(device_id_t dev, const uint8_t *buf, size_t len);
    void (*on_addr)(device_id_t dev, bool has_addr, const ble_addr_t *addr);
    void (*on_seen)(device_id_t dev, int rssi);
    void (*on_discovering)(bool discovering);
} ble_link_callbacks_t;

/* Devices with a saved address are reconnected automatically whenever they advertise. */
void ble_link_start(const ble_link_callbacks_t *callbacks, const bool has_addr[DEV_COUNT],
                    const ble_addr_t addr[DEV_COUNT], bool active);

/* Inactive disconnects everything and stops scanning; going active again reconnects saved devices. */
void ble_link_set_active(bool active);

/* Scans for this long even when no device is waiting to connect, reporting every recognised device seen. */
void ble_link_discover(uint32_t duration_ms);
void ble_link_connect(device_id_t dev);
void ble_link_disconnect(device_id_t dev);
/* Returns true when the device itself was told to drop its pairing, not just this board. */
bool ble_link_forget(device_id_t dev);
bool ble_link_write(device_id_t dev, const uint8_t *buf, size_t len);
