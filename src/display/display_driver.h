#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <lvgl.h>

// Initializes the ST7701 RGB565 panel (320x820 native) with true synchronized double-buffering,
// internal-SRAM LVGL partial draw buffer, cache-friendly tiled 90° landscape rotator (820x320),
// active-low backlight PWM, and dedicated Core 1 LVGL task.
bool display_init(uint8_t initial_brightness_pct);

// Thread-safe LVGL mutex helpers (always lock before touching LVGL objects from other tasks).
bool display_lock(int timeout_ms = 2000);
void display_unlock();

// Set backlight brightness smoothly (0 = OFF, 100 = max brightness).
void display_set_brightness(uint8_t pct);
uint8_t display_get_brightness();

// Toggle 180-degree landscape orientation (false = normal 90° CW, true = flipped 180°).
// Must be called while holding display_lock() (or before ui_init()).
void display_set_flipped(bool flipped_180);
bool display_is_flipped();

// Performance telemetry helpers (reset before animation, read after to measure actual FPS & us/frame).
void display_perf_reset();
void display_perf_log(const char* tag);

// Returns LVGL display pointer.
lv_display_t* display_get_lv_disp();
