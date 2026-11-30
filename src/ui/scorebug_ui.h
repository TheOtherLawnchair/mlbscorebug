#pragma once

#include "../scorebug_model.h"
#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>

// Builds all persistent LVGL UI state containers once at boot (zero dynamic allocation during runtime).
// Must be called while holding display_lock().
void ui_init();

// Renders the provided ScorebugSnapshot across the active state container,
// applying ambient micro-interactions (score odometer roll, pitch strip slide,
// out-dot snap, Live <-> Between horizontal wipe) when `animate` is true.
// Must be called while holding display_lock().
void ui_render_snapshot(const ScorebugSnapshot& snap, bool animate = true);

// Updates live per-second countdown timers (Pre-Game, ST Off-Day, Off-Season) without
// needing a network poll. Must be called while holding display_lock().
void ui_tick_countdowns(const ScorebugSnapshot& snap);

// Updates OTA progress bar immediately on screen. Thread-safe (locks display internally).
void ui_show_ota_progress(uint8_t percent, const char* status_text);

// Ambient animation hooks callable by AnimationManager (must hold display_lock()):
void ui_pulse_team_bar(bool is_home);
void ui_roll_score(bool is_home, int new_val, bool animate = true);
void ui_flash_base(int base_num_1_to_3); // 1=1st, 2=2nd, 3=3rd
void ui_slide_in_postgame();             // Quiet right-to-left slide on EVT_GAME_LOSS
void ui_cancel_ambient_anims();

// Returns the persistent top-most overlay layer reserved for event animations.
lv_obj_t* ui_get_overlay_layer();

// Shows (or toggles off) the sleek double-tap Device Info overlay (http://<name>.local,
// LAN IP + scannable QR code, RSSI, FW version, stream delay) for `duration_ms`.
// Must be called while holding display_lock().
void ui_toggle_device_info_overlay(const char* device_name, const char* ip_str,
                                   const char* fw_version, int rssi,
                                   uint8_t stream_delay_sec, bool postseason_follow,
                                   uint32_t team_accent, uint32_t duration_ms = 10000);
bool ui_is_device_info_visible();
