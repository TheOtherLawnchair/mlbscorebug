#pragma once

#include "config_store.h"
#include <stdbool.h>

typedef void (*SerialCliCallback)(const char* line);

// Initialize Improv Wi-Fi Serial v1 + ASCII Serial CLI multiplexer.
void improv_serial_init(SerialCliCallback cli_cb);

// Pump Serial RX/TX: handles binary Improv Wi-Fi Serial packets from ESP Web Tools
// while transparently routing newline-terminated ASCII commands to cli_cb.
void improv_serial_loop(DeviceConfig& cfg);

// True while an Improv Wi-Fi provisioning handshake is actively connecting to STA.
bool improv_serial_is_provisioning();
