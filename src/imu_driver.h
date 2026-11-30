#pragma once

#include <stdbool.h>
#include <stdint.h>

struct ImuStatus {
    bool present;
    uint8_t i2c_addr;
    uint8_t chip_id;
    float ax_g;
    float ay_g;
    float az_g;
    bool flipped_180;
};

// Initialize the QMI8658 6-axis IMU on the shared I2C bus (call after rtc_driver_init()).
// Performs an initial orientation sample so boot orientation can be applied immediately.
bool imu_driver_init();

// Returns true if QMI8658 responded with expected chip ID (0x05).
bool imu_driver_available();

// Poll QMI8658 at ~50Hz from the Arduino main loop (Core 1 — same task as RTC Wire access).
// Sets `out_orientation_changed` when debounced gravity flips 180° (only if `auto_flip_enabled`).
// Sets `out_double_tap` when a crisp double-tap impulse is detected on the enclosure.
void imu_driver_poll(bool auto_flip_enabled, bool& out_orientation_changed, bool& out_double_tap);

// Returns current IMU orientation state (false = normal 90° CW landscape, true = flipped 180°).
bool imu_driver_is_flipped();

// Returns latest IMU diagnostics snapshot.
ImuStatus imu_driver_get_status();
