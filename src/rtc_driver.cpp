#include "rtc_driver.h"
#include "board_config.h"
#include <Arduino.h>
#include <Wire.h>
#include <sys/time.h>

static bool s_rtc_present = false;

static uint8_t bcd_to_dec(uint8_t v) { return ((v >> 4) * 10) + (v & 0x0F); }
static uint8_t dec_to_bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

// Portable UTC struct tm -> time_t without touching process TZ
static time_t timegm_utc(const struct tm* t) {
    int y = t->tm_year + 1900;
    int m = t->tm_mon + 1;
    int d = t->tm_mday;
    if (m <= 2) { y -= 1; m += 12; }
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    uint32_t yoe = (uint32_t)(y - era * 400);
    uint32_t doy = (153 * (m - 3) + 2) / 5 + d - 1;
    uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + (int64_t)doe - 719468;
    return (time_t)(days * 86400LL + t->tm_hour * 3600LL + t->tm_min * 60LL + t->tm_sec);
}

bool rtc_driver_init() {
    Wire.begin((int)BOARD_I2C_SDA_PIN, (int)BOARD_I2C_SCL_PIN, 400000);
    Wire.beginTransmission(BOARD_RTC_I2C_ADDR);
    uint8_t err = Wire.endTransmission();
    s_rtc_present = (err == 0);
    if (s_rtc_present) {
        // Ensure Control_1 (0x00) has STOP=0 and 24-hour mode (bit1=0)
        Wire.beginTransmission(BOARD_RTC_I2C_ADDR);
        Wire.write(0x00);
        Wire.write(0x00);
        Wire.endTransmission();
        Serial.println("[RTC] PCF85063 detected @ 0x51 (SDA=15, SCL=7)");
    } else {
        Serial.printf("[RTC] PCF85063 not responding (err=%u)\n", err);
    }
    return s_rtc_present;
}

bool rtc_driver_available() {
    return s_rtc_present;
}

bool rtc_driver_read_utc(time_t& out_utc) {
    if (!s_rtc_present) return false;
    Wire.beginTransmission(BOARD_RTC_I2C_ADDR);
    Wire.write(0x04); // Seconds register
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom((uint8_t)BOARD_RTC_I2C_ADDR, (uint8_t)7) != 7) return false;

    uint8_t r_sec  = Wire.read();
    uint8_t r_min  = Wire.read();
    uint8_t r_hour = Wire.read();
    uint8_t r_day  = Wire.read();
    uint8_t r_wday = Wire.read();
    uint8_t r_mon  = Wire.read();
    uint8_t r_year = Wire.read();
    (void)r_wday;

    // Bit 7 of seconds register is Oscillator Stop (OS) flag
    if (r_sec & 0x80) {
        Serial.println("[RTC] PCF85063 OS flag set (time uninitialized)");
        return false;
    }

    int year = 2000 + bcd_to_dec(r_year);
    int mon  = bcd_to_dec(r_mon & 0x1F);
    int day  = bcd_to_dec(r_day & 0x3F);
    int hour = bcd_to_dec(r_hour & 0x3F);
    int min  = bcd_to_dec(r_min & 0x7F);
    int sec  = bcd_to_dec(r_sec & 0x7F);

    if (year < 2025 || year > 2099 || mon < 1 || mon > 12 || day < 1 || day > 31) {
        return false;
    }

    struct tm t = {};
    t.tm_year = year - 1900;
    t.tm_mon  = mon - 1;
    t.tm_mday = day;
    t.tm_hour = hour;
    t.tm_min  = min;
    t.tm_sec  = sec;
    out_utc = timegm_utc(&t);
    return true;
}

bool rtc_driver_write_utc(time_t utc_epoch) {
    if (!s_rtc_present || utc_epoch < 1735689600L) return false; // < 2025-01-01
    struct tm t = {};
    gmtime_r(&utc_epoch, &t);
    int yr = (t.tm_year + 1900) - 2000;
    if (yr < 0 || yr > 99) return false;

    Wire.beginTransmission(BOARD_RTC_I2C_ADDR);
    Wire.write(0x04);
    Wire.write(dec_to_bcd((uint8_t)t.tm_sec) & 0x7F); // Clears OS bit
    Wire.write(dec_to_bcd((uint8_t)t.tm_min));
    Wire.write(dec_to_bcd((uint8_t)t.tm_hour));
    Wire.write(dec_to_bcd((uint8_t)t.tm_mday));
    Wire.write((uint8_t)(t.tm_wday & 0x07));
    Wire.write(dec_to_bcd((uint8_t)(t.tm_mon + 1)));
    Wire.write(dec_to_bcd((uint8_t)yr));
    bool ok = (Wire.endTransmission() == 0);
    if (ok) {
        Serial.printf("[RTC] Synced PCF85063 to %04d-%02d-%02d %02d:%02d:%02d UTC\n",
                      t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                      t.tm_hour, t.tm_min, t.tm_sec);
    }
    return ok;
}

bool rtc_driver_seed_system_clock() {
    time_t rtc_utc = 0;
    if (!rtc_driver_read_utc(rtc_utc)) return false;
    struct timeval tv = { .tv_sec = rtc_utc, .tv_usec = 0 };
    settimeofday(&tv, nullptr);
    struct tm t = {};
    gmtime_r(&rtc_utc, &t);
    Serial.printf("[RTC] Seeded system clock from PCF85063: %04d-%02d-%02d %02d:%02d:%02d UTC\n",
                  t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
                  t.tm_hour, t.tm_min, t.tm_sec);
    return true;
}
