#include "display_driver.h"
#include "../board_config.h"

#include <Arduino.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/ledc.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_lcd_panel_ops.h"
#include "st7701_bsp/esp_lcd_st7701.h"
#include "io_additions/esp_lcd_panel_io_additions.h"

static SemaphoreHandle_t s_lvgl_mux = nullptr;
static SemaphoreHandle_t s_vsync_sem = nullptr;
static lv_display_t* s_disp = nullptr;
static uint8_t* s_draw_buf = nullptr;
static uint16_t* s_fb = nullptr; // Single PSRAM hardware framebuffer (320x820 RGB565)
static uint8_t s_current_brightness = 85;
static volatile bool s_flipped_180 = false;

// Frame timing telemetry (tracks whole-frame totals across multi-strip flushes)
static struct {
    uint32_t frames;
    uint64_t total_rot_us;
    uint64_t total_wait_us;
    uint32_t max_rot_us;
    uint64_t total_pixels;
    int64_t  window_start_us;
    uint32_t cur_frame_rot_us;
    bool     cur_frame_vsync_done;
} s_perf = {};

// Verified official Waveshare ESP32-S3-LCD-3.16 ST7701 initialization command table.
static const st7701_lcd_init_cmd_t kSt7701InitCmds[] = {
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x13}, 5, 0},
    {0xEF, (const uint8_t[]){0x08}, 1, 0},
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x10}, 5, 0},
    {0xC0, (const uint8_t[]){0xE5, 0x02}, 2, 0},
    {0xC1, (const uint8_t[]){0x15, 0x0A}, 2, 0},
    {0xC2, (const uint8_t[]){0x07, 0x02}, 2, 0},
    {0xCC, (const uint8_t[]){0x10}, 1, 0},
    {0xB0, (const uint8_t[]){0x00, 0x08, 0x51, 0x0D, 0xCE, 0x06, 0x00, 0x08, 0x08, 0x24, 0x05, 0xD0, 0x0F, 0x6F, 0x36, 0x1F}, 16, 0},
    {0xB1, (const uint8_t[]){0x00, 0x10, 0x4F, 0x0C, 0x11, 0x05, 0x00, 0x07, 0x07, 0x18, 0x02, 0xD3, 0x11, 0x6E, 0x34, 0x1F}, 16, 0},
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x11}, 5, 0},
    {0xB0, (const uint8_t[]){0x4D}, 1, 0},
    {0xB1, (const uint8_t[]){0x37}, 1, 0},
    {0xB2, (const uint8_t[]){0x87}, 1, 0},
    {0xB3, (const uint8_t[]){0x80}, 1, 0},
    {0xB5, (const uint8_t[]){0x4A}, 1, 0},
    {0xB7, (const uint8_t[]){0x85}, 1, 0},
    {0xB8, (const uint8_t[]){0x21}, 1, 0},
    {0xB9, (const uint8_t[]){0x00, 0x13}, 2, 0},
    {0xC0, (const uint8_t[]){0x09}, 1, 0},
    {0xC1, (const uint8_t[]){0x78}, 1, 0},
    {0xC2, (const uint8_t[]){0x78}, 1, 0},
    {0xD0, (const uint8_t[]){0x88}, 1, 0},
    {0xE0, (const uint8_t[]){0x80, 0x00, 0x02}, 3, 100},
    {0xE1, (const uint8_t[]){0x0F, 0xA0, 0x00, 0x00, 0x10, 0xA0, 0x00, 0x00, 0x00, 0x60, 0x60}, 11, 0},
    {0xE2, (const uint8_t[]){0x30, 0x30, 0x60, 0x60, 0x45, 0xA0, 0x00, 0x00, 0x46, 0xA0, 0x00, 0x00, 0x00}, 13, 0},
    {0xE3, (const uint8_t[]){0x00, 0x00, 0x33, 0x33}, 4, 0},
    {0xE4, (const uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE5, (const uint8_t[]){0x0F, 0x4A, 0xA0, 0xA0, 0x11, 0x4A, 0xA0, 0xA0, 0x13, 0x4A, 0xA0, 0xA0, 0x15, 0x4A, 0xA0, 0xA0}, 16, 0},
    {0xE6, (const uint8_t[]){0x00, 0x00, 0x33, 0x33}, 4, 0},
    {0xE7, (const uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE8, (const uint8_t[]){0x10, 0x4A, 0xA0, 0xA0, 0x12, 0x4A, 0xA0, 0xA0, 0x14, 0x4A, 0xA0, 0xA0, 0x16, 0x4A, 0xA0, 0xA0}, 16, 0},
    {0xEB, (const uint8_t[]){0x02, 0x00, 0x4E, 0x4E, 0xEE, 0x44, 0x00}, 7, 0},
    {0xED, (const uint8_t[]){0xFF, 0xFF, 0x04, 0x56, 0x72, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x27, 0x65, 0x40, 0xFF, 0xFF}, 16, 0},
    {0xEF, (const uint8_t[]){0x08, 0x08, 0x08, 0x40, 0x3F, 0x64}, 6, 0},
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x13}, 5, 0},
    {0xE8, (const uint8_t[]){0x00, 0x0E}, 2, 0},
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x00}, 5, 0},
    {0x11, (const uint8_t[]){0x00}, 0, 120},
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x13}, 5, 0},
    {0xE8, (const uint8_t[]){0x00, 0x0C}, 2, 10},
    {0xE8, (const uint8_t[]){0x00, 0x00}, 2, 0},
    {0xFF, (const uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x00}, 5, 0},
    {0x3A, (const uint8_t[]){0x55}, 1, 0},
    {0x36, (const uint8_t[]){0x00}, 1, 0},
    {0x35, (const uint8_t[]){0x00}, 1, 0},
    {0x29, (const uint8_t[]){0x00}, 0, 20},
};

static uint32_t pct_to_active_low_duty(uint8_t pct) {
    if (pct > 100) pct = 100;
    uint32_t scaled = (uint32_t)pct * 255U / 100U;
    return 255U - scaled;
}

static void backlight_init(uint8_t initial_pct) {
    s_current_brightness = initial_pct > 100 ? 100 : initial_pct;
    ledc_timer_config_t timer_conf = {};
    timer_conf.speed_mode = LEDC_LOW_SPEED_MODE;
    timer_conf.duty_resolution = LEDC_TIMER_8_BIT;
    timer_conf.timer_num = LEDC_TIMER_3;
    timer_conf.freq_hz = BOARD_LCD_BL_FREQ_HZ;
    timer_conf.clk_cfg = LEDC_AUTO_CLK;
    ESP_ERROR_CHECK_WITHOUT_ABORT(ledc_timer_config(&timer_conf));

    ledc_channel_config_t ch_conf = {};
    ch_conf.gpio_num = BOARD_LCD_BL_PIN;
    ch_conf.speed_mode = LEDC_LOW_SPEED_MODE;
    ch_conf.channel = LEDC_CHANNEL_1;
    ch_conf.intr_type = LEDC_INTR_DISABLE;
    ch_conf.timer_sel = LEDC_TIMER_3;
    ch_conf.duty = pct_to_active_low_duty(s_current_brightness);
    ch_conf.hpoint = 0;
    ESP_ERROR_CHECK_WITHOUT_ABORT(ledc_channel_config(&ch_conf));
}

void display_set_brightness(uint8_t pct) {
    if (pct > 100) pct = 100;
    s_current_brightness = pct;
    uint32_t duty = pct_to_active_low_duty(pct);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}

uint8_t display_get_brightness() {
    return s_current_brightness;
}

void display_set_flipped(bool flipped_180) {
    if (s_flipped_180 == flipped_180) return;
    s_flipped_180 = flipped_180;
    if (s_disp) {
        lv_obj_t* scr = lv_screen_active();
        if (scr) lv_obj_invalidate(scr);
    }
    Serial.printf("[DISP] Orientation set -> %s\n", flipped_180 ? "FLIPPED 180" : "NORMAL");
}

bool display_is_flipped() {
    return s_flipped_180;
}

void display_perf_reset() {
    memset(&s_perf, 0, sizeof(s_perf));
    s_perf.window_start_us = esp_timer_get_time();
}

void display_perf_log(const char* tag) {
    int64_t elapsed_us = esp_timer_get_time() - s_perf.window_start_us;
    if (s_perf.frames == 0 || elapsed_us <= 0) return;
    float fps = (float)s_perf.frames * 1000000.0f / (float)elapsed_us;
    uint32_t avg_rot  = (uint32_t)(s_perf.total_rot_us  / s_perf.frames);
    uint32_t avg_wait = (uint32_t)(s_perf.total_wait_us / s_perf.frames);
    uint32_t avg_px   = (uint32_t)(s_perf.total_pixels  / s_perf.frames);
    Serial.printf("[PERF] %s | frames=%lu fps=%.1f | avg_px=%lu rot=%luus vsync=%luus | max_rot=%luus\n",
                  tag ? tag : "UI",
                  (unsigned long)s_perf.frames, fps,
                  (unsigned long)avg_px, (unsigned long)avg_rot,
                  (unsigned long)avg_wait, (unsigned long)s_perf.max_rot_us);
}

IRAM_ATTR static bool on_frame_buf_complete_cb(esp_lcd_panel_handle_t panel,
                                               const esp_lcd_rgb_panel_event_data_t* edata,
                                               void* user_ctx) {
    BaseType_t high_task_awoken = pdFALSE;
    if (s_vsync_sem) {
        xSemaphoreGiveFromISR(s_vsync_sem, &high_task_awoken);
    }
    return high_task_awoken == pdTRUE;
}

static void lvgl_tick_cb(void* arg) {
    lv_tick_inc(2);
}

// Single-pass -O3 90° Rotator from zero-wait-state INTERNAL SRAM draw buffer directly to s_fb!
// - ZERO PSRAM reads (`src` lives in 240MHz internal DRAM -> 1-cycle strided column reads)
// - ZERO intermediate tile copy
// - 4x-unrolled 32-bit aligned sequential writes into PSRAM `dst_fb`
// - Walks `ny` ASCENDING (c: src_w-1 -> 0) matching the top-to-bottom LCD scan beam!
static void IRAM_ATTR __attribute__((optimize("O3")))
rotate_sram_to_fb(const uint16_t* __restrict__ src,
                  int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                  uint16_t* __restrict__ dst_fb) {
    const int32_t src_w = x2 - x1 + 1;
    const int32_t src_h = y2 - y1 + 1;
    const int32_t ny_start = (LCD_NATIVE_V_RES - 1) - x2;
    uint16_t* drow = dst_fb + (size_t)ny_start * LCD_NATIVE_H_RES + y1;

    if (((y1 & 1) == 0) && ((src_h & 1) == 0)) {
        const int32_t stride = src_w;
        const int32_t stride2 = src_w * 2;
        const int32_t pairs = src_h >> 1;
        for (int32_t c = src_w - 1; c >= 0; --c) {
            const uint16_t* s = src + c;
            uint32_t* __restrict__ d32 = (uint32_t*)drow;
            int32_t p = pairs;
            while (p >= 4) {
                uint32_t w0 = (uint32_t)s[0] | ((uint32_t)s[stride] << 16);
                s += stride2;
                uint32_t w1 = (uint32_t)s[0] | ((uint32_t)s[stride] << 16);
                s += stride2;
                uint32_t w2 = (uint32_t)s[0] | ((uint32_t)s[stride] << 16);
                s += stride2;
                uint32_t w3 = (uint32_t)s[0] | ((uint32_t)s[stride] << 16);
                s += stride2;
                d32[0] = w0;
                d32[1] = w1;
                d32[2] = w2;
                d32[3] = w3;
                d32 += 4;
                p -= 4;
            }
            while (p-- > 0) {
                *d32++ = (uint32_t)s[0] | ((uint32_t)s[stride] << 16);
                s += stride2;
            }
            drow += LCD_NATIVE_H_RES;
        }
    } else {
        for (int32_t c = src_w - 1; c >= 0; --c) {
            const uint16_t* s = src + c;
            for (int32_t r = 0; r < src_h; ++r) {
                drow[r] = *s;
                s += src_w;
            }
            drow += LCD_NATIVE_H_RES;
        }
    }
}

// Matching single-pass -O3 180°-flipped landscape rotator (270° CW / 90° CCW):
// nx = 319 - y, ny = x (walks ny ascending matching LCD scan beam, 32-bit aligned PSRAM writes!)
static void IRAM_ATTR __attribute__((optimize("O3")))
rotate_sram_to_fb_180(const uint16_t* __restrict__ src,
                      int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                      uint16_t* __restrict__ dst_fb) {
    const int32_t src_w = x2 - x1 + 1;
    const int32_t src_h = y2 - y1 + 1;
    const int32_t nx_start = (LCD_NATIVE_H_RES - 1) - y2;
    uint16_t* drow = dst_fb + (size_t)x1 * LCD_NATIVE_H_RES + nx_start;

    if (((nx_start & 1) == 0) && ((src_h & 1) == 0)) {
        const int32_t stride = src_w;
        const int32_t stride2 = src_w * 2;
        const int32_t pairs = src_h >> 1;
        const uint16_t* bottom_row = src + (size_t)(src_h - 1) * src_w;
        for (int32_t c = 0; c < src_w; ++c) {
            const uint16_t* s = bottom_row + c;
            uint32_t* __restrict__ d32 = (uint32_t*)drow;
            int32_t p = pairs;
            while (p >= 4) {
                uint32_t w0 = (uint32_t)s[0] | ((uint32_t)s[-stride] << 16);
                s -= stride2;
                uint32_t w1 = (uint32_t)s[0] | ((uint32_t)s[-stride] << 16);
                s -= stride2;
                uint32_t w2 = (uint32_t)s[0] | ((uint32_t)s[-stride] << 16);
                s -= stride2;
                uint32_t w3 = (uint32_t)s[0] | ((uint32_t)s[-stride] << 16);
                s -= stride2;
                d32[0] = w0;
                d32[1] = w1;
                d32[2] = w2;
                d32[3] = w3;
                d32 += 4;
                p -= 4;
            }
            while (p-- > 0) {
                *d32++ = (uint32_t)s[0] | ((uint32_t)s[-stride] << 16);
                s -= stride2;
            }
            drow += LCD_NATIVE_H_RES;
        }
    } else {
        const uint16_t* bottom_row = src + (size_t)(src_h - 1) * src_w;
        for (int32_t c = 0; c < src_w; ++c) {
            const uint16_t* s = bottom_row + c;
            for (int32_t r = 0; r < src_h; ++r) {
                drow[r] = *s;
                s -= src_w;
            }
            drow += LCD_NATIVE_H_RES;
        }
    }
}

// Keep y1 even and y2 odd so every native row write into s_fb is 32-bit aligned
static void lvgl_rounder_cb(lv_event_t* e) {
    lv_area_t* a = lv_event_get_invalidated_area(e);
    if (!a) return;
    a->y1 = a->y1 & ~1;
    a->y2 = a->y2 | 1;
    if (a->y2 >= UI_HEIGHT) a->y2 = UI_HEIGHT - 1;
}

static void lvgl_flush_cb(lv_display_t* disp, const lv_area_t* area, uint8_t* color_p) {
    const int32_t w = area->x2 - area->x1 + 1;
    const int32_t h = area->y2 - area->y1 + 1;
    const uint32_t px = (uint32_t)w * (uint32_t)h;
    const bool is_last = lv_display_flush_is_last(disp);

    // Wait for VSYNC ONCE per frame ONLY on full-height sliding frames (y1 == 0, w >= 64)
    // so large Tier 1/Tier 2 slides stay tear-free while Tier 3 & progress bars run at 60 FPS!
    if (!s_perf.cur_frame_vsync_done && s_vsync_sem && area->y1 == 0 && w >= 64) {
        s_perf.cur_frame_vsync_done = true;
        int64_t tw0 = esp_timer_get_time();
        xSemaphoreTake(s_vsync_sem, 0);
        xSemaphoreTake(s_vsync_sem, pdMS_TO_TICKS(28));
        s_perf.total_wait_us += (uint64_t)(esp_timer_get_time() - tw0);
    }

    int64_t t0 = esp_timer_get_time();
    if (s_flipped_180) {
        rotate_sram_to_fb_180((const uint16_t*)color_p, area->x1, area->y1, area->x2, area->y2, s_fb);
    } else {
        rotate_sram_to_fb((const uint16_t*)color_p, area->x1, area->y1, area->x2, area->y2, s_fb);
    }
    uint32_t rot_us = (uint32_t)(esp_timer_get_time() - t0);

    s_perf.total_rot_us += rot_us;
    s_perf.cur_frame_rot_us += rot_us;
    s_perf.total_pixels += px;

    if (is_last) {
        if (s_perf.cur_frame_rot_us > s_perf.max_rot_us) {
            s_perf.max_rot_us = s_perf.cur_frame_rot_us;
        }
        s_perf.cur_frame_rot_us = 0;
        s_perf.cur_frame_vsync_done = false;
        s_perf.frames++;
    }

    lv_display_flush_ready(disp);
}

bool display_lock(int timeout_ms) {
    if (!s_lvgl_mux) return false;
    TickType_t ticks = (timeout_ms < 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTake(s_lvgl_mux, ticks) == pdTRUE;
}

void display_unlock() {
    if (s_lvgl_mux) {
        xSemaphoreGive(s_lvgl_mux);
    }
}

static void lvgl_port_task(void* arg) {
    (void)arg;
    for (;;) {
        uint32_t delay_ms = 10;
        if (display_lock(500)) {
            delay_ms = lv_timer_handler();
            display_unlock();
        }
        if (delay_ms > 12) delay_ms = 12;
        if (delay_ms < 1) delay_ms = 1;
        vTaskDelay(pdMS_TO_TICKS(delay_ms));
    }
}

static esp_lcd_panel_handle_t init_st7701_rgb_panel() {
    spi_line_config_t line_config = {};
    line_config.cs_io_type = IO_TYPE_GPIO;
    line_config.cs_gpio_num = BOARD_LCD_SPI_CS;
    line_config.scl_io_type = IO_TYPE_GPIO;
    line_config.scl_gpio_num = BOARD_LCD_SPI_SCK;
    line_config.sda_io_type = IO_TYPE_GPIO;
    line_config.sda_gpio_num = BOARD_LCD_SPI_SDO;
    line_config.io_expander = nullptr;

    esp_lcd_panel_io_3wire_spi_config_t io_config = ST7701_PANEL_IO_3WIRE_SPI_CONFIG(line_config, 0);
    esp_lcd_panel_io_handle_t io_handle = nullptr;
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_3wire_spi(&io_config, &io_handle));

    esp_lcd_rgb_panel_config_t rgb_config = {};
    rgb_config.clk_src = LCD_CLK_SRC_DEFAULT;
    rgb_config.dma_burst_size = 64;
    rgb_config.bounce_buffer_size_px = BOARD_LCD_BOUNCE_LINES * LCD_NATIVE_H_RES;
    // Single hardware framebuffer + 20-line SRAM bounce buffers + beam-raced tiled rotation:
    // Eliminates 35ms front->back PSRAM sync stalls and eliminates dual-FB partial-draw ghosting!
    rgb_config.num_fbs = 1;
    rgb_config.data_width = 16;
    rgb_config.bits_per_pixel = 16;
    rgb_config.de_gpio_num = BOARD_LCD_RGB_DE;
    rgb_config.pclk_gpio_num = BOARD_LCD_RGB_PCLK;
    rgb_config.vsync_gpio_num = BOARD_LCD_RGB_VSYNC;
    rgb_config.hsync_gpio_num = BOARD_LCD_RGB_HSYNC;
    rgb_config.disp_gpio_num = -1;
    rgb_config.flags.fb_in_psram = true;

    // BGR bus order matching Waveshare ST7701 panel wiring
    rgb_config.data_gpio_nums[0]  = BOARD_LCD_RGB_B0;
    rgb_config.data_gpio_nums[1]  = BOARD_LCD_RGB_B1;
    rgb_config.data_gpio_nums[2]  = BOARD_LCD_RGB_B2;
    rgb_config.data_gpio_nums[3]  = BOARD_LCD_RGB_B3;
    rgb_config.data_gpio_nums[4]  = BOARD_LCD_RGB_B4;

    rgb_config.data_gpio_nums[5]  = BOARD_LCD_RGB_G0;
    rgb_config.data_gpio_nums[6]  = BOARD_LCD_RGB_G1;
    rgb_config.data_gpio_nums[7]  = BOARD_LCD_RGB_G2;
    rgb_config.data_gpio_nums[8]  = BOARD_LCD_RGB_G3;
    rgb_config.data_gpio_nums[9]  = BOARD_LCD_RGB_G4;
    rgb_config.data_gpio_nums[10] = BOARD_LCD_RGB_G5;

    rgb_config.data_gpio_nums[11] = BOARD_LCD_RGB_R0;
    rgb_config.data_gpio_nums[12] = BOARD_LCD_RGB_R1;
    rgb_config.data_gpio_nums[13] = BOARD_LCD_RGB_R2;
    rgb_config.data_gpio_nums[14] = BOARD_LCD_RGB_R3;
    rgb_config.data_gpio_nums[15] = BOARD_LCD_RGB_R4;

    rgb_config.timings.pclk_hz = BOARD_LCD_PCLK_HZ;
    rgb_config.timings.h_res = LCD_NATIVE_H_RES;
    rgb_config.timings.v_res = LCD_NATIVE_V_RES;
    rgb_config.timings.hsync_pulse_width = BOARD_LCD_HSYNC_PULSE;
    rgb_config.timings.hsync_back_porch = BOARD_LCD_HSYNC_BACK_PORCH;
    rgb_config.timings.hsync_front_porch = BOARD_LCD_HSYNC_FRONT_PORCH;
    rgb_config.timings.vsync_pulse_width = BOARD_LCD_VSYNC_PULSE;
    rgb_config.timings.vsync_back_porch = BOARD_LCD_VSYNC_BACK_PORCH;
    rgb_config.timings.vsync_front_porch = BOARD_LCD_VSYNC_FRONT_PORCH;

    st7701_vendor_config_t vendor_config = {};
    vendor_config.rgb_config = &rgb_config;
    vendor_config.init_cmds = kSt7701InitCmds;
    vendor_config.init_cmds_size = sizeof(kSt7701InitCmds) / sizeof(kSt7701InitCmds[0]);
    vendor_config.flags.mirror_by_cmd = 1;
    vendor_config.flags.enable_io_multiplex = 0;

    esp_lcd_panel_dev_config_t panel_config = {};
    panel_config.reset_gpio_num = BOARD_LCD_RGB_RESET;
    panel_config.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
    panel_config.bits_per_pixel = 16;
    panel_config.vendor_config = &vendor_config;

    esp_lcd_panel_handle_t panel_handle = nullptr;
    ESP_ERROR_CHECK(esp_lcd_new_panel_st7701(io_handle, &panel_config, &panel_handle));

    esp_lcd_rgb_panel_event_callbacks_t cbs = {};
    cbs.on_frame_buf_complete = on_frame_buf_complete_cb;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_register_event_callbacks(panel_handle, &cbs, nullptr));

    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel_handle));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel_handle));

    void* fb0 = nullptr;
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_get_frame_buffer(panel_handle, 1, &fb0));
    s_fb = (uint16_t*)fb0;
    memset(s_fb, 0, (size_t)LCD_NATIVE_H_RES * LCD_NATIVE_V_RES * sizeof(uint16_t));
    return panel_handle;
}

struct PanelInitCtx {
    esp_lcd_panel_handle_t handle;
    SemaphoreHandle_t done_sem;
};

static void panel_init_core0_task(void* arg) {
    PanelInitCtx* ctx = (PanelInitCtx*)arg;
    ctx->handle = init_st7701_rgb_panel();
    xSemaphoreGive(ctx->done_sem);
    vTaskDelete(nullptr);
}

bool display_init(uint8_t initial_brightness_pct) {
    backlight_init(0);

    s_lvgl_mux = xSemaphoreCreateMutex();
    s_vsync_sem = xSemaphoreCreateBinary();
    if (!s_lvgl_mux || !s_vsync_sem) {
        Serial.println("[DISP] ERROR: failed to create semaphores");
        return false;
    }

    // Initialize ST7701 RGB panel on Core 0 so the 1.65kHz GDMA bounce-buffer ISR runs
    // on Core 0 instead of preempting LVGL rendering & rotation on Core 1!
    PanelInitCtx pctx = { nullptr, xSemaphoreCreateBinary() };
    if (!pctx.done_sem) return false;
    xTaskCreatePinnedToCore(panel_init_core0_task, "lcd_init0", 4096, &pctx, 5, nullptr, 0);
    xSemaphoreTake(pctx.done_sem, portMAX_DELAY);
    vSemaphoreDelete(pctx.done_sem);

    esp_lcd_panel_handle_t panel_handle = pctx.handle;
    if (!panel_handle || !s_fb) {
        Serial.println("[DISP] ERROR: ST7701 init or framebuffer fetch failed");
        return false;
    }

    lv_init();
    s_disp = lv_display_create(UI_WIDTH, UI_HEIGHT);
    lv_display_set_flush_cb(s_disp, lvgl_flush_cb);
    lv_display_add_event_cb(s_disp, lvgl_rounder_cb, LV_EVENT_INVALIDATE_AREA, nullptr);
    lv_display_set_user_data(s_disp, panel_handle);

    // 16KB INTERNAL SRAM partial draw buffer:
    // - LVGL renders 100% in zero-wait-state 240MHz internal DRAM (0 PSRAM draw traffic!)
    // - Leaves ~78KB free internal SRAM so mbedTLS HTTPS handshakes have >35KB headroom!
    constexpr size_t draw_bytes = 16 * 1024;
    s_draw_buf = (uint8_t*)heap_caps_aligned_alloc(4, draw_bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_draw_buf) {
        Serial.println("[DISP] WARN: SRAM draw buffer alloc failed, falling back to PSRAM");
        s_draw_buf = (uint8_t*)heap_caps_aligned_alloc(4, draw_bytes, MALLOC_CAP_SPIRAM);
        if (!s_draw_buf) {
            Serial.println("[DISP] ERROR: draw buffer alloc failed");
            return false;
        }
    }
    memset(s_draw_buf, 0, draw_bytes);
    lv_display_set_buffers(s_disp, s_draw_buf, nullptr, draw_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);

    lv_obj_t* scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    esp_timer_create_args_t tick_args = {};
    tick_args.callback = &lvgl_tick_cb;
    tick_args.name = "lvgl_tick";
    esp_timer_handle_t tick_timer = nullptr;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, 2000));

    xTaskCreatePinnedToCore(lvgl_port_task, "lvgl_task", 8192, nullptr, 5, nullptr, 1);

    delay(50);
    display_set_brightness(initial_brightness_pct);
    display_perf_reset();

    Serial.printf("[DISP] Ready: 820x320 single-FB 16KB-SRAM -O3 rotated (Core0-ISR, PCLK=%uMHz, bounce=%ulines, fb=%p, SRAM=%uKB, PSRAM=%uKB)\n",
                  (unsigned)(BOARD_LCD_PCLK_HZ / 1000000),
                  (unsigned)BOARD_LCD_BOUNCE_LINES,
                  s_fb,
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    return true;
}

lv_display_t* display_get_lv_disp() {
    return s_disp;
}
