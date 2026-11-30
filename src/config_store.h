#pragma once

#include <Arduino.h>
#include <stdint.h>

struct DeviceConfig {
    char wifi_ssid[64];
    char wifi_pass[64];
    uint16_t team_id;
    char tz_posix[64];
    char device_name[48];
    char ota_channel[16];            // "beta" or "stable"
    char ota_manifest_base_url[192]; // e.g. "https://raw.githubusercontent.com/user/repo/main/ota"
    uint8_t brightness;              // 5..100
    bool night_dim_enabled;
    uint16_t night_start_min;        // minutes from midnight, default 23*60+30 = 1410
    uint16_t night_end_min;          // minutes from midnight, default 6*60+30 = 390
    uint8_t night_brightness;        // 0..30 (0 = backlight off during night window)
    bool animations_enabled;         // Enable kinetic event animations (default true)
    uint8_t stream_delay_sec;        // Anti-spoiler broadcast delay buffer in seconds (0..90, default 0)
    bool postseason_auto_follow;     // Follow active MLB Postseason games when tracked team isn't playing (default true)
    bool offseason_clock_enabled;    // Show Swiss desk clock in Off-Season until <=30 days to Spring Training (default true)
    bool imu_auto_flip;              // Auto-rotate display 180° using QMI8658 IMU (default true)
    bool setup_complete;             // False on fresh universal_release until user picks team/TZ at /setup
};

// Load config from NVS; on first boot (uninitialized namespace), seeds from
// compile-time profile defaults in secrets.h (if present) + platformio.ini build flags.
void config_init_and_load(DeviceConfig& cfg);

// Persist full config to NVS.
bool config_save(const DeviceConfig& cfg);

// Clear saved Wi-Fi SSID & password in NVS (preserving team/TZ/settings) for router changes.
bool config_reset_wifi(DeviceConfig& cfg);

// Rapid power-cycle detector for manual Captive Portal trigger (4 boots < 8s).
// Increments NVS boot counter on boot; returns true if portal should be forced.
bool config_check_and_bump_rapid_boot();

// Clears rapid boot counter once uptime >= 15 seconds.
void config_clear_rapid_boot_counter();

// Returns current rapid boot counter (for diagnostics).
uint8_t config_get_rapid_boot_counter();

// Reset NVS namespace to compile-time defaults (factory reset).
void config_factory_reset(DeviceConfig& cfg);
