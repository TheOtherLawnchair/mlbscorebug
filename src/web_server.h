#pragma once

#include "config_store.h"
#include "scorebug_model.h"
#include "events.h"

typedef void (*ModeChangeCallback)(DisplayMode new_mode);
typedef void (*ConfigChangedCallback)(bool wifi_changed, bool team_changed, bool tz_changed);
typedef void (*AnimTriggerCallback)(ScorebugEventType type, int variant);
typedef void (*AnimDemoToggleCallback)(bool active);

// Starts the local HTTP web server on port 80 (serves both Captive Portal setup in AP mode
// and the full sleek Scorebug Control Panel + Animation Test Bench in normal STA mode).
void web_server_init(DeviceConfig* cfg,
                     ModeChangeCallback on_mode_change,
                     ConfigChangedCallback on_cfg_change,
                     AnimTriggerCallback on_anim_trigger = nullptr,
                     AnimDemoToggleCallback on_demo_toggle = nullptr);

// Must be called regularly from main loop.
void web_server_loop();

// Update current mode/state reflected in /api/status.
void web_server_set_runtime_info(DisplayMode mode, ScreenState state, const char* last_poll_detail);

// Update active persistent error code (empty string if healthy) reflected in /api/status.
void web_server_set_error_code(const char* error_code);
