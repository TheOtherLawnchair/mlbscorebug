#include "imu_driver.h"
#include "board_config.h"

#include <Arduino.h>
#include <Wire.h>
#include <math.h>

// QMI8658 register map (standard datasheet)
static constexpr uint8_t QMI_REG_WHO_AM_I = 0x00; // Expected: 0x05
static constexpr uint8_t QMI_REG_REVISION = 0x01;
static constexpr uint8_t QMI_REG_CTRL1    = 0x02; // Bit 6: ADDR_AI (auto-increment)
static constexpr uint8_t QMI_REG_CTRL2    = 0x03; // Accel FS & ODR: 0x16 = ±4g @ 125Hz
static constexpr uint8_t QMI_REG_CTRL7    = 0x08; // Bit 0: aEN (accel enable)
static constexpr uint8_t QMI_REG_AX_L     = 0x35; // 6 bytes: AX_L, AX_H, AY_L, AY_H, AZ_L, AZ_H
static constexpr float   QMI_ACCEL_LSB_4G = 8192.0f;

static ImuStatus s_imu = {};

// Gravity low-pass filter for high-pass tap detection + debounced 180° orientation
static float    s_gx = 0.0f, s_gy = 0.0f, s_gz = 0.0f;
static bool     s_filter_init = false;
static uint32_t s_last_poll_ms = 0;

// Debounced orientation flip tracking (~1.4s sustained gravity before flipping)
static bool     s_candidate_flip = false;
static uint32_t s_candidate_since_ms = 0;

// Double-tap state machine
// Captures crisp short impulses (>0.45g dynamic jerk that drop back <0.25g within 200ms)
// separated by 140..550ms, rejecting slow pickups/slides and single bumps.
static bool     s_in_spike = false;
static uint32_t s_spike_start_ms = 0;
static uint32_t s_first_tap_ms = 0;
static uint32_t s_tap_cooldown_until_ms = 0;

static bool qmi_write_reg(uint8_t addr, uint8_t reg, uint8_t val) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    Wire.write(val);
    return (Wire.endTransmission() == 0);
}

static bool qmi_read_regs(uint8_t addr, uint8_t reg, uint8_t* buf, size_t len) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(addr, (uint8_t)len) != len) return false;
    for (size_t i = 0; i < len; ++i) {
        buf[i] = Wire.read();
    }
    return true;
}

static bool qmi_read_accel(float& ax, float& ay, float& az) {
    uint8_t raw[6] = {};
    if (!qmi_read_regs(s_imu.i2c_addr, QMI_REG_AX_L, raw, 6)) return false;
    int16_t rx = (int16_t)((raw[1] << 8) | raw[0]);
    int16_t ry = (int16_t)((raw[3] << 8) | raw[2]);
    int16_t rz = (int16_t)((raw[5] << 8) | raw[4]);
    ax = (float)rx / QMI_ACCEL_LSB_4G;
    ay = (float)ry / QMI_ACCEL_LSB_4G;
    az = (float)rz / QMI_ACCEL_LSB_4G;
    return true;
}

// Determine whether landscape orientation should be flipped 180° from gravity vector.
// Native panel is 320(W) x 820(H), software-rotated 90° CW into 820x320 landscape:
// When upright in landscape, gravity sits predominantly along the native short axis (X on QMI8658).
// We use hysteresis (|axis| > 0.55g) so flat-on-table placement keeps its current orientation.
static bool eval_gravity_flip(float ax, float ay, float az, bool current_flip) {
    (void)az;
    // On Waveshare ESP32-S3-LCD-3.16, native short axis aligns with QMI8658 X (USB-C on one end).
    // If the board is lying nearly flat (|ax| < 0.55g and |ay| < 0.55g), hold current orientation.
    // Verified on hardware during setup: normal upright landscape has ax > +0.55g (or calibrated sign).
    const float vert = ax;
    if (fabsf(vert) < 0.55f || fabsf(ay) > 0.65f) {
        return current_flip;
    }
    return (vert < -0.55f);
}

bool imu_driver_init() {
    memset(&s_imu, 0, sizeof(s_imu));
    const uint8_t addrs[2] = { BOARD_IMU_I2C_ADDR, 0x6A };
    for (int i = 0; i < 2; ++i) {
        uint8_t who = 0;
        if (qmi_read_regs(addrs[i], QMI_REG_WHO_AM_I, &who, 1) && who == 0x05) {
            s_imu.present = true;
            s_imu.i2c_addr = addrs[i];
            s_imu.chip_id = who;
            break;
        }
    }

    if (!s_imu.present) {
        Serial.println("[IMU] QMI8658 not detected on I2C (0x6B/0x6A)");
        return false;
    }

    // Configure QMI8658: auto-increment (CTRL1=0x40), ±4g @ 125Hz (CTRL2=0x16), accel enable (CTRL7=0x01)
    qmi_write_reg(s_imu.i2c_addr, QMI_REG_CTRL1, 0x40);
    qmi_write_reg(s_imu.i2c_addr, QMI_REG_CTRL2, 0x16);
    qmi_write_reg(s_imu.i2c_addr, QMI_REG_CTRL7, 0x01);
    delay(20);

    float ax = 0, ay = 0, az = 0;
    if (qmi_read_accel(ax, ay, az)) {
        s_imu.ax_g = ax;
        s_imu.ay_g = ay;
        s_imu.az_g = az;
        s_gx = ax; s_gy = ay; s_gz = az;
        s_filter_init = true;
        s_imu.flipped_180 = eval_gravity_flip(ax, ay, az, false);
        s_candidate_flip = s_imu.flipped_180;
    }

    Serial.printf("[IMU] QMI8658 ready @ 0x%02X (id=0x%02X) | accel=(%.2f, %.2f, %.2f)g | flip180=%d\n",
                  s_imu.i2c_addr, s_imu.chip_id, s_imu.ax_g, s_imu.ay_g, s_imu.az_g,
                  (int)s_imu.flipped_180);
    return true;
}

bool imu_driver_available() {
    return s_imu.present;
}

void imu_driver_poll(bool auto_flip_enabled, bool& out_orientation_changed, bool& out_double_tap) {
    out_orientation_changed = false;
    out_double_tap = false;
    if (!s_imu.present) return;

    const uint32_t now_ms = millis();
    if (now_ms - s_last_poll_ms < 20) return; // 50 Hz
    s_last_poll_ms = now_ms;

    float ax = 0, ay = 0, az = 0;
    if (!qmi_read_accel(ax, ay, az)) return;

    s_imu.ax_g = ax;
    s_imu.ay_g = ay;
    s_imu.az_g = az;

    if (!s_filter_init) {
        s_gx = ax; s_gy = ay; s_gz = az;
        s_filter_init = true;
        return;
    }

    // High-pass dynamic impulse magnitude before updating gravity baseline
    const float dyn = fabsf(ax - s_gx) + fabsf(ay - s_gy) + fabsf(az - s_gz);

    // Smooth gravity vector (tau ~ 0.16s at 50Hz)
    s_gx = 0.88f * s_gx + 0.12f * ax;
    s_gy = 0.88f * s_gy + 0.12f * ay;
    s_gz = 0.88f * s_gz + 0.12f * az;

    // 1. Debounced 180° orientation check (requires 1.4s sustained gravity so bumps never flip)
    if (auto_flip_enabled) {
        bool want_flip = eval_gravity_flip(s_gx, s_gy, s_gz, s_imu.flipped_180);
        if (want_flip != s_imu.flipped_180) {
            if (want_flip != s_candidate_flip) {
                s_candidate_flip = want_flip;
                s_candidate_since_ms = now_ms;
            } else if (now_ms - s_candidate_since_ms >= 1400) {
                s_imu.flipped_180 = want_flip;
                out_orientation_changed = true;
                s_tap_cooldown_until_ms = now_ms + 1500; // Suppress tap detection while flipping
                Serial.printf("[IMU] Auto-orientation -> %s (g=%.2f,%.2f,%.2f)\n",
                              s_imu.flipped_180 ? "FLIPPED 180" : "NORMAL", s_gx, s_gy, s_gz);
            }
        } else {
            s_candidate_flip = s_imu.flipped_180;
            s_candidate_since_ms = now_ms;
        }
    }

    // 2. Crisp double-tap detector
    if ((int32_t)(now_ms - s_tap_cooldown_until_ms) < 0) {
        s_in_spike = false;
        s_first_tap_ms = 0;
        return;
    }

    if (!s_in_spike) {
        if (dyn > 0.42f) {
            s_in_spike = true;
            s_spike_start_ms = now_ms;
        }
    } else {
        uint32_t dur = now_ms - s_spike_start_ms;
        if (dur > 220) {
            // Sustained motion (picking up / sliding device) — reject as tap
            s_in_spike = false;
            s_first_tap_ms = 0;
            s_tap_cooldown_until_ms = now_ms + 500;
        } else if (dyn < 0.24f) {
            // Clean short tap pulse completed!
            s_in_spike = false;
            if (s_first_tap_ms != 0 && (now_ms - s_first_tap_ms) >= 130 && (now_ms - s_first_tap_ms) <= 580) {
                out_double_tap = true;
                s_first_tap_ms = 0;
                s_tap_cooldown_until_ms = now_ms + 1200;
                Serial.printf("[IMU] Double-tap detected! (g=%.2f,%.2f,%.2f)\n", s_gx, s_gy, s_gz);
            } else {
                s_first_tap_ms = now_ms;
            }
        }
    }

    if (s_first_tap_ms != 0 && (now_ms - s_first_tap_ms) > 620) {
        s_first_tap_ms = 0;
    }
}

bool imu_driver_is_flipped() {
    return s_imu.flipped_180;
}

ImuStatus imu_driver_get_status() {
    return s_imu;
}
