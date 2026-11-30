#pragma once

#include <time.h>
#include <stdbool.h>

// Initializes I2C (SDA=GPIO15, SCL=GPIO7) and probes onboard PCF85063 RTC @ 0x51.
bool rtc_driver_init();

// Returns true if RTC was detected on I2C bus.
bool rtc_driver_available();

// Reads UTC epoch from PCF85063. Returns true if oscillator is valid and year >= 2025.
bool rtc_driver_read_utc(time_t& out_utc);

// Writes UTC epoch into PCF85063 (called after NTP sync).
bool rtc_driver_write_utc(time_t utc_epoch);

// On boot, seeds system clock from PCF85063 if RTC time is valid.
bool rtc_driver_seed_system_clock();
