#pragma once

#include <stdint.h>
#include "driver/gpio.h"

// Verified hardware pinout for Waveshare ESP32-S3-LCD-3.16
// Source: waveshareteam/ESP32-S3-LCD-3.16 (examples/arduino/examples/08_LVGL_V9_Test & 02_PCF85063_Test)

// Native panel resolution (portrait). Software-rotated 90° CW in LVGL to 820x320 landscape.
#define LCD_NATIVE_H_RES        320
#define LCD_NATIVE_V_RES        820
#define UI_WIDTH                820
#define UI_HEIGHT               320

// I2C Bus (PCF85063 RTC @ 0x51, QMI8658 IMU @ 0x6B)
#define BOARD_I2C_SCL_PIN       GPIO_NUM_7
#define BOARD_I2C_SDA_PIN       GPIO_NUM_15
#define BOARD_RTC_I2C_ADDR      0x51
#define BOARD_IMU_I2C_ADDR      0x6B

// Backlight PWM (ACTIVE-LOW: LEDC duty 0 = 100% brightness, 255 = OFF)
#define BOARD_LCD_BL_PIN        GPIO_NUM_6
#define BOARD_LCD_BL_FREQ_HZ    50000

// 3-Wire SPI for ST7701 command init (direct GPIOs, no IO expander)
#define BOARD_LCD_SPI_CS        GPIO_NUM_0
#define BOARD_LCD_SPI_SCK       GPIO_NUM_2
#define BOARD_LCD_SPI_SDO       GPIO_NUM_1

// RGB565 Control & Reset
#define BOARD_LCD_RGB_RESET     GPIO_NUM_16
#define BOARD_LCD_RGB_HSYNC     GPIO_NUM_38
#define BOARD_LCD_RGB_VSYNC     GPIO_NUM_39
#define BOARD_LCD_RGB_DE        GPIO_NUM_40
#define BOARD_LCD_RGB_PCLK      GPIO_NUM_41

// RGB565 16-bit Parallel Data Bus
#define BOARD_LCD_RGB_R0        GPIO_NUM_17
#define BOARD_LCD_RGB_R1        GPIO_NUM_46
#define BOARD_LCD_RGB_R2        GPIO_NUM_3
#define BOARD_LCD_RGB_R3        GPIO_NUM_8
#define BOARD_LCD_RGB_R4        GPIO_NUM_18

#define BOARD_LCD_RGB_G0        GPIO_NUM_14
#define BOARD_LCD_RGB_G1        GPIO_NUM_13
#define BOARD_LCD_RGB_G2        GPIO_NUM_12
#define BOARD_LCD_RGB_G3        GPIO_NUM_11
#define BOARD_LCD_RGB_G4        GPIO_NUM_10
#define BOARD_LCD_RGB_G5        GPIO_NUM_9

#define BOARD_LCD_RGB_B0        GPIO_NUM_21
#define BOARD_LCD_RGB_B1        GPIO_NUM_5
#define BOARD_LCD_RGB_B2        GPIO_NUM_45
#define BOARD_LCD_RGB_B3        GPIO_NUM_48
#define BOARD_LCD_RGB_B4        GPIO_NUM_47

// RGB Timing (Waveshare verified timings; 14MHz PCLK = 40.3Hz VSYNC with generous PSRAM headroom)
#define BOARD_LCD_PCLK_HZ           (14 * 1000 * 1000)
#define BOARD_LCD_HSYNC_PULSE       6
#define BOARD_LCD_HSYNC_BACK_PORCH  30
#define BOARD_LCD_HSYNC_FRONT_PORCH 30
#define BOARD_LCD_VSYNC_PULSE       40
#define BOARD_LCD_VSYNC_BACK_PORCH  20
#define BOARD_LCD_VSYNC_FRONT_PORCH 20
// CRITICAL: LCD_NATIVE_V_RES / BOARD_LCD_BOUNCE_LINES MUST be an EVEN integer!
// ESP-IDF's CONFIG_LCD_RGB_RESTART_IN_VSYNC resets bb_eof_count=0 and restarts DMA at bb[0],
// so an odd buffer count (e.g. 820/20 = 41) swaps bb[0] and bb[1] on lines 0..39 (far right
// of landscape screen)! 820/10 = 82 (even) keeps bb[0]=lines 0..9 and bb[1]=lines 10..19 aligned.
#define BOARD_LCD_BOUNCE_LINES      10
#ifdef __cplusplus
static_assert((LCD_NATIVE_V_RES % (BOARD_LCD_BOUNCE_LINES * 2)) == 0,
              "LCD_NATIVE_V_RES / BOARD_LCD_BOUNCE_LINES must be even for VSYNC bounce-buffer parity");
#endif

// Watchdog & Reliability constants
#define WDT_TIMEOUT_SECONDS         30
#define WIFI_PORTAL_FALLBACK_MS     (90 * 1000)
#define RAPID_BOOT_THRESHOLD        4
#define RAPID_BOOT_CLEAR_MS         15000
#define OTA_STABILITY_CONFIRM_MS    60000
#define OTA_BOOT_CHECK_DELAY_MS     120000
#define STALE_DATA_THRESHOLD_MS     (180 * 1000)
