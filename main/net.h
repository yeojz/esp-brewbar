#pragma once

#include <stdbool.h>
#include <stdint.h>

#define NET_SSID_MAX 33 /* 32 characters and the terminator */
#define NET_PASSWORD_MAX 65
#define NET_SCAN_MAX 12

typedef enum {
    NET_NOT_SET_UP,
    NET_CONNECTING,
    NET_CONNECTED,
    NET_WRONG_PASSWORD,
    NET_NOT_FOUND,
} net_state_t;

typedef struct {
    char ssid[NET_SSID_MAX];
    int8_t rssi;
    bool secured;
} net_network_t;

typedef struct {
    net_state_t state;
    char ssid[NET_SSID_MAX];
    char ip[16];
    bool time_synced; /* internet time received since start */
    bool scanning;
    uint8_t network_count;
    net_network_t networks[NET_SCAN_MAX]; /* strongest first, no duplicates */
} net_status_t;

/* Starts Wi-Fi with the saved network, if any, and syncs the clock from the internet once connected. */
void net_start(void);

void net_status(net_status_t *out);
void net_scan(void);

/* Saves the network and connects to it. An empty password joins an open network. */
void net_connect(const char *ssid, const char *password);
void net_forget(void);

/* Called with the station's address once connected, for services that listen on it. */
typedef void (*net_connected_cb_t)(void);
void net_on_connected(net_connected_cb_t cb);
