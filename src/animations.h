#pragma once

#include "events.h"
#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>

typedef void (*AnimDoneCallback)(ScorebugEventType finished_event, bool chain_game_win);
typedef void (*AnimBeforeExitCallback)(ScorebugEventType exiting_event);

// Initializes all persistent reusable overlay animation widgets inside `overlay_layer`.
// Zero dynamic allocation happens during runtime animations. Must be called under display_lock().
void anim_init(lv_obj_t* overlay_layer);

// Enable/disable animations globally (backed by NVS DeviceConfig.animations_enabled).
void anim_set_enabled(bool enabled);
bool anim_is_enabled();

// Cleanly cancels any running LVGL animations (`lv_anim_delete`), stops completion timers,
// and resets all overlay widgets to hidden baseline. Safe under display_lock().
void anim_cancel_all();

// Triggers the appropriate Tier 1 / Tier 2 / Tier 3 animation for `evt`.
// Cleanly interrupts any currently active animation without leaking memory.
// When `fast_demo` is true (Demo Reel), uses shortened preview durations; otherwise uses
// full real-game hold durations (20s HR/Run/Triple Play, 3m Win/Walk-Off).
// `on_before_exit` fires right before a Tier 1 exit shutter retracts (so underlying
// Between-Innings / Post-Game screens can be staged invisibly behind the shutter).
// Must be called while holding display_lock().
void anim_trigger(const ScorebugEvent& evt,
                  AnimDoneCallback on_done = nullptr,
                  bool fast_demo = false,
                  AnimBeforeExitCallback on_before_exit = nullptr);

// Returns true if an overlay animation is currently playing.
bool anim_is_running();
bool anim_is_fullscreen();
uint8_t anim_current_priority();
ScorebugEventType anim_current_event();

// Animation Demo Reel controller (cycles through full highlight reel with 2s pauses
// on top of Live Inning preview). Call anim_demo_tick() from main loop.
void anim_demo_set_active(bool active);
bool anim_demo_is_active();
void anim_demo_tick(uint16_t team_id, const ScorebugSnapshot& base_snap);
