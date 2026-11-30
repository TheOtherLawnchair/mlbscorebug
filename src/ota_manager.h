#pragma once

#include "config_store.h"
#include "scorebug_model.h"
#include <stdbool.h>
#include <stdint.h>

typedef void (*OtaProgressCallback)(uint8_t percent, const char* status_text);

// Logs running OTA partition & rollback verification state on boot.
void ota_init(OtaProgressCallback progress_cb);

// Calls esp_ota_mark_app_valid_cancel_rollback() once Wi-Fi connected, LVGL healthy,
// and uptime >= 60s. Safe to call repeatedly from main loop.
void ota_check_confirm_rollback(bool wifi_connected, bool lvgl_ready);

// Returns true if an OTA check is currently queued or running.
bool ota_is_busy();

// Queue an immediate pull-based OTA check (executed safely in network task).
void ota_request_check_now(bool force = false);

// Called from network task to run queued or scheduled (boot+2m / 3:30 AM) OTA checks.
// Automatically skips scheduled checks while a game is LIVE or BETWEEN innings.
void ota_network_tick(const DeviceConfig& cfg, ScreenState current_state);

// Returns last OTA check result string & running partition label for web UI / diagnostics.
const char* ota_last_status();
const char* ota_running_partition_label();
bool ota_is_rollback_confirmed();
