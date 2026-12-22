#include "scorebug_ui.h"
#include "../board_config.h"
#include "../mlb_teams.h"
#include "../fonts/fonts.h"
#include "../display/display_driver.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "esp_heap_caps.h"

#ifndef FW_VERSION
#define FW_VERSION "1.0.0"
#endif

// Strict Design System Tokens
static constexpr uint32_t COL_BG       = 0x000000;
static constexpr uint32_t COL_STRIP    = 0x141416;
static constexpr uint32_t COL_DIV      = 0x1F1F23;
static constexpr uint32_t COL_TEXT     = 0xFFFFFF;
static constexpr uint32_t COL_SUB      = 0xA1A1AA;
static constexpr uint32_t COL_MUTED    = 0x71717A;
static constexpr uint32_t COL_DIM      = 0x52525B;
static constexpr uint32_t COL_BASE_ON  = 0xF59E0B;
static constexpr uint32_t COL_BASE_OFF = 0x3F3F46;
static constexpr uint32_t COL_OUT_ON   = 0xEF4444;
static constexpr uint32_t COL_OUT_OFF  = 0x27272A;
static constexpr uint32_t COL_WIN      = 0x10B981;
static constexpr uint32_t COL_LOSS     = 0xEF4444;
static constexpr uint32_t COL_SAVE     = 0x38BDF8;

static lv_color_t dim_color_40(uint32_t hex) {
    uint8_t r = ((hex >> 16) & 0xFF) * 38 / 100;
    uint8_t g = ((hex >> 8) & 0xFF) * 38 / 100;
    uint8_t b = (hex & 0xFF) * 38 / 100;
    return lv_color_make(r, g, b);
}

static lv_obj_t* make_box(lv_obj_t* parent, int32_t x, int32_t y, int32_t w, int32_t h,
                          uint32_t bg_hex, lv_opa_t opa = LV_OPA_COVER) {
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    return o;
}

static lv_obj_t* make_hairline_v(lv_obj_t* parent, int32_t x, int32_t y, int32_t h) {
    return make_box(parent, x, y, 1, h, COL_DIV, LV_OPA_COVER);
}

static lv_obj_t* make_hairline_h(lv_obj_t* parent, int32_t x, int32_t y, int32_t w) {
    return make_box(parent, x, y, w, 1, COL_DIV, LV_OPA_COVER);
}

static lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color_hex,
                            int32_t x, int32_t y, const char* txt = "",
                            lv_text_align_t align = LV_TEXT_ALIGN_LEFT, int32_t width = LV_SIZE_CONTENT) {
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color_hex), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_pos(l, x, y);
    if (width != LV_SIZE_CONTENT) {
        lv_obj_set_width(l, width);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    }
    lv_label_set_text(l, txt);
    return l;
}

static inline void set_visible(lv_obj_t* obj, bool vis) {
    if (!obj) return;
    lv_obj_set_hidden(obj, !vis);
}

// ---------- LVGL Animation Exec Callbacks ----------
static void exec_set_x(void* obj, int32_t v) { lv_obj_set_x((lv_obj_t*)obj, v); }
static void exec_set_y(void* obj, int32_t v) { lv_obj_set_y((lv_obj_t*)obj, v); }
static void exec_set_w(void* obj, int32_t v) { lv_obj_set_width((lv_obj_t*)obj, v); }

// ---------- Anti-aliased 3-base floating rotated squares canvas (NO home plate, NO paths!) ----------
static constexpr int kBasesW = 148;
static constexpr int kBasesH = 92;
static uint16_t* s_bases_buf = nullptr;
static lv_obj_t* s_bases_canvas = nullptr;
static bool s_base_on[3] = {false, false, false}; // [0]=1st, [1]=2nd, [2]=3rd
static int s_base_flash_idx = -1;
static lv_timer_t* s_base_flash_timer = nullptr;

static inline uint16_t rgb888_to_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

static void draw_diamond(uint16_t* fb, int w, int h, float cx, float cy, float R,
                         bool occupied, uint32_t on_hex = COL_BASE_ON) {
    const uint8_t on_r = (on_hex >> 16) & 0xFF;
    const uint8_t on_g = (on_hex >> 8) & 0xFF;
    const uint8_t on_b = on_hex & 0xFF;
    const uint8_t off_r = (COL_BASE_OFF >> 16) & 0xFF;
    const uint8_t off_g = (COL_BASE_OFF >> 8) & 0xFF;
    const uint8_t off_b = COL_BASE_OFF & 0xFF;

    const float stroke = 2.1f;
    const float inv_s2 = 0.70710678f;

    int x0 = (int)floorf(cx - R - 2); if (x0 < 0) x0 = 0;
    int x1 = (int)ceilf(cx + R + 2);  if (x1 >= w) x1 = w - 1;
    int y0 = (int)floorf(cy - R - 2); if (y0 < 0) y0 = 0;
    int y1 = (int)ceilf(cy + R + 2);  if (y1 >= h) y1 = h - 1;

    for (int y = y0; y <= y1; ++y) {
        float dy = fabsf((float)y - cy);
        for (int x = x0; x <= x1; ++x) {
            float dx = fabsf((float)x - cx);
            float sd = ((dx + dy) - R) * inv_s2;
            if (occupied) {
                float alpha = 0.5f - sd;
                if (alpha < 0.0f) alpha = 0.0f;
                if (alpha > 1.0f) alpha = 1.0f;
                if (alpha > 0.01f) {
                    fb[y * w + x] = rgb888_to_rgb565((uint8_t)(on_r * alpha),
                                                     (uint8_t)(on_g * alpha),
                                                     (uint8_t)(on_b * alpha));
                }
            } else {
                float outer = 0.5f - sd;
                float inner = 0.5f - (-sd - stroke);
                float a = fminf(outer, inner);
                if (a < 0.0f) a = 0.0f;
                if (a > 1.0f) a = 1.0f;
                if (a > 0.01f) {
                    fb[y * w + x] = rgb888_to_rgb565((uint8_t)(off_r * a),
                                                     (uint8_t)(off_g * a),
                                                     (uint8_t)(off_b * a));
                }
            }
        }
    }
}

static void redraw_bases_internal(bool on1, bool on2, bool on3, int flash_idx) {
    if (!s_bases_buf || !s_bases_canvas) return;
    s_base_on[0] = on1; s_base_on[1] = on2; s_base_on[2] = on3;
    memset(s_bases_buf, 0, (size_t)kBasesW * kBasesH * sizeof(uint16_t));
    // Exactly 3 floating rotated squares arranged in an open upward-pointing triangle:
    // 2nd top-center, 3rd bottom-left, 1st bottom-right. NO home plate, NO paths.
    const float R = 19.5f;
    const float R_flash = 22.5f;
    draw_diamond(s_bases_buf, kBasesW, kBasesH, 74.0f,  24.0f, (flash_idx == 2) ? R_flash : R,
                 on2 || (flash_idx == 2), (flash_idx == 2) ? 0xFBBF24 : COL_BASE_ON); // 2nd
    draw_diamond(s_bases_buf, kBasesW, kBasesH, 40.0f,  58.0f, (flash_idx == 3) ? R_flash : R,
                 on3 || (flash_idx == 3), (flash_idx == 3) ? 0xFBBF24 : COL_BASE_ON); // 3rd
    draw_diamond(s_bases_buf, kBasesW, kBasesH, 108.0f, 58.0f, (flash_idx == 1) ? R_flash : R,
                 on1 || (flash_idx == 1), (flash_idx == 1) ? 0xFBBF24 : COL_BASE_ON); // 1st
    lv_obj_invalidate(s_bases_canvas);
}

static void base_flash_timer_cb(lv_timer_t* t) {
    (void)t;
    s_base_flash_idx = -1;
    s_base_flash_timer = nullptr;
    redraw_bases_internal(s_base_on[0], s_base_on[1], s_base_on[2], -1);
}

// ---------- UI Widget Registry ----------
static struct {
    // Persistent locked left score anchor (shared across States 1, 2, 3, 4)
    lv_obj_t* left_anchor;
    lv_obj_t* away_bar;
    lv_obj_t* away_tri;
    lv_obj_t* away_sub;
    lv_obj_t* away_score_clip;
    lv_obj_t* away_runs;
    lv_obj_t* away_runs_old;
    lv_obj_t* home_bar;
    lv_obj_t* home_tri;
    lv_obj_t* home_sub;
    lv_obj_t* home_score_clip;
    lv_obj_t* home_runs;
    lv_obj_t* home_runs_old;
    lv_obj_t* left_footer;

    // Clipped right viewport (279..820) for clean Live <-> Between & Post-Game slides
    lv_obj_t* main_viewport;

    // State 1: Live
    lv_obj_t* st_live;
    lv_obj_t* live_inning;
    lv_obj_t* live_out_dots[3];
    lv_obj_t* live_count;
    lv_obj_t* live_p_name;
    lv_obj_t* live_p_count;
    lv_obj_t* live_p_sub;
    lv_obj_t* live_b_name;
    lv_obj_t* live_b_today;
    lv_obj_t* live_b_sub;
    lv_obj_t* live_strip;
    lv_obj_t* live_strip_inner;
    lv_obj_t* live_speed;
    lv_obj_t* live_unit;
    lv_obj_t* live_pitch_type;
    lv_obj_t* live_fallback;
    lv_obj_t* live_nh_pill;
    lv_obj_t* live_nh_lbl;

    // State 2: Between Innings
    lv_obj_t* st_between;
    lv_obj_t* btw_inning;
    lv_obj_t* btw_due_hdr;
    lv_obj_t* btw_due_slot[3];
    lv_obj_t* btw_due_name[3];
    lv_obj_t* btw_due_line[3];
    lv_obj_t* btw_due_season[3];
    lv_obj_t* btw_p_bar;
    lv_obj_t* btw_p_name;
    lv_obj_t* btw_p_stats;
    lv_obj_t* btw_nh_lbl;

    // State 3: Pre-Game
    lv_obj_t* st_pregame;
    lv_obj_t* pre_kicker;
    lv_obj_t* pre_time;
    lv_obj_t* pre_countdown;
    lv_obj_t* pre_venue_lbl;
    lv_obj_t* pre_weather_lbl;
    lv_obj_t* pre_tv_lbl;
    lv_obj_t* pre_prob_hdr;
    lv_obj_t* pre_prob_div;
    lv_obj_t* pre_away_tri;
    lv_obj_t* pre_away_p;
    lv_obj_t* pre_away_p_sub;
    lv_obj_t* pre_home_tri;
    lv_obj_t* pre_home_p;
    lv_obj_t* pre_home_p_sub;
    lv_obj_t* pre_st_strip;
    lv_obj_t* pre_st_od_val;

    // State 4: Post-Game
    lv_obj_t* st_postgame;
    lv_obj_t* post_final;
    lv_obj_t* post_summary;
    lv_obj_t* post_dec_w_grp;
    lv_obj_t* post_dec_w_val;
    lv_obj_t* post_dec_l_grp;
    lv_obj_t* post_dec_l_val;
    lv_obj_t* post_dec_sv_grp;
    lv_obj_t* post_dec_sv_val;
    lv_obj_t* post_perf_name[2];
    lv_obj_t* post_perf_line[2];
    lv_obj_t* post_perf_sub[2];

    // State 5a: Regular Season Off-Day
    lv_obj_t* st_offday;
    lv_obj_t* off_bar;
    lv_obj_t* off_tri;
    lv_obj_t* off_rec;
    lv_obj_t* off_next_opp;
    lv_obj_t* off_next_dt;
    lv_obj_t* off_next_det;
    lv_obj_t* off_div_hdr;
    lv_obj_t* off_row_tick[5];
    lv_obj_t* off_row_tri[5];
    lv_obj_t* off_row_wl[5];
    lv_obj_t* off_row_gb[5];
    lv_obj_t* off_row_l10[5];
    lv_obj_t* off_row_strk[5];

    // State 5b: Spring Training Off-Day
    lv_obj_t* st_st_offday;
    lv_obj_t* sto_bar;
    lv_obj_t* sto_tri;
    lv_obj_t* sto_next_opp;
    lv_obj_t* sto_next_dt;
    lv_obj_t* sto_next_venue;
    lv_obj_t* sto_dd;
    lv_obj_t* sto_hh;
    lv_obj_t* sto_mm;
    lv_obj_t* sto_od_footer;

    // State 6: Off-Season (Dual mode: Swiss Desk Clock >30d out, auto-shifts to Countdown <=30d)
    lv_obj_t* st_offseason;
    lv_obj_t* os_bar;
    lv_obj_t* os_countdown_grp;
    lv_obj_t* os_sublabel;
    lv_obj_t* os_matchup;
    lv_obj_t* os_date_venue;
    lv_obj_t* os_ddd;
    lv_obj_t* os_hh;
    lv_obj_t* os_mm;
    lv_obj_t* os_clock_grp;
    lv_obj_t* os_clk_date;
    lv_obj_t* os_clk_time;
    lv_obj_t* os_clk_ampm;
    lv_obj_t* os_clk_st_days;
    lv_obj_t* os_clk_st_sub;

    // Utility states
    lv_obj_t* st_boot;
    lv_obj_t* boot_label;
    lv_obj_t* boot_err_label;
    lv_obj_t* boot_ver_label;
    lv_obj_t* st_portal;
    lv_obj_t* portal_qr;
    lv_obj_t* st_setup_team;
    lv_obj_t* setup_qr;
    lv_obj_t* setup_ip_url;
    lv_obj_t* setup_mdns_url;
    lv_obj_t* st_ota;
    lv_obj_t* ota_title;
    lv_obj_t* ota_bar;
    lv_obj_t* ota_sub;

    // Global subtle offline/stale indicator
    lv_obj_t* stale_badge;

    // Persistent top-most overlay layer for AnimationManager
    lv_obj_t* overlay_layer;

    // Double-tap Full-Screen Device Settings Overlay (above all screens)
    lv_obj_t* info_card;
    lv_obj_t* info_bar;
    lv_obj_t* info_qr;
    lv_obj_t* info_url;
    lv_obj_t* info_meta;
} ui;

static lv_timer_t* s_info_timer = nullptr;
static bool s_info_visible = false;

// Ambient diff tracking for in-place micro-interactions
static ScreenState s_prev_state = STATE_BOOT;
static int s_prev_away_runs = -1;
static int s_prev_home_runs = -1;
static int s_prev_outs = -1;
static char s_prev_pitch_sig[48] = "";

// Out-dot snap callback (grows dot 14 -> 18 -> 14 centered around its nominal position)
struct OutDotMeta { int32_t cx; int32_t cy; };
static const OutDotMeta kOutDotCenters[3] = { {72, 194}, {104, 194}, {136, 194} };

static void exec_out_dot_size(void* obj, int32_t d) {
    lv_obj_t* o = (lv_obj_t*)obj;
    int idx = (int)(intptr_t)lv_obj_get_user_data(o);
    if (idx < 0 || idx > 2) return;
    lv_obj_set_size(o, d, d);
    lv_obj_set_pos(o, kOutDotCenters[idx].cx - d / 2, kOutDotCenters[idx].cy - d / 2);
}

static void build_left_anchor(lv_obj_t* scr) {
    ui.left_anchor = make_box(scr, 0, 0, 279, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);
    make_hairline_v(ui.left_anchor, 278, 20, 280);

    // Master vertical frame: top rail y=32, bottom rail y=284.
    // Exact 64px optical lockup: BOS (34px) + 14px gap + 56-49 (16px) == Score (64px)!
    // Both left stack and score share exact flush top, flush bottom, and vertical center in each 96px bar.

    // Away row: bar y=32..128 (h=96, center=80), optical ink y=48..112 (16px margin top & bottom)
    ui.away_bar = make_box(ui.left_anchor, 0, 32, 4, 96, 0xFFFFFF);
    ui.away_tri = make_label(ui.left_anchor, &inter_bold_46, COL_TEXT, 22, 37, "BOS");
    ui.away_sub = make_label(ui.left_anchor, &inter_semibold_22, COL_SUB, 22, 89, "56-49", LV_TEXT_ALIGN_LEFT, 130);

    // Clipped odometer container for Away score (y_rel=4 -> global optical ink y=48..112)
    ui.away_score_clip = make_box(ui.left_anchor, 148, 44, 112, 72, COL_BG, LV_OPA_TRANSP);
    ui.away_runs_old   = make_label(ui.away_score_clip, &inter_bold_84, COL_TEXT, 0, -72, "3", LV_TEXT_ALIGN_RIGHT, 112);
    ui.away_runs       = make_label(ui.away_score_clip, &inter_bold_84, COL_TEXT, 0, 4,   "3", LV_TEXT_ALIGN_RIGHT, 112);
    set_visible(ui.away_runs_old, false);

    // Home row: bar y=188..284 (h=96, center=236), optical ink y=204..268 (16px margin top & bottom)
    ui.home_bar = make_box(ui.left_anchor, 0, 188, 4, 96, 0xFFFFFF);
    ui.home_tri = make_label(ui.left_anchor, &inter_bold_46, COL_TEXT, 22, 193, "NYY");
    ui.home_sub = make_label(ui.left_anchor, &inter_semibold_22, COL_SUB, 22, 245, "64-41", LV_TEXT_ALIGN_LEFT, 130);

    // Clipped odometer container for Home score (y_rel=4 -> global optical ink y=204..268)
    ui.home_score_clip = make_box(ui.left_anchor, 148, 200, 112, 72, COL_BG, LV_OPA_TRANSP);
    ui.home_runs_old   = make_label(ui.home_score_clip, &inter_bold_84, COL_TEXT, 0, -72, "5", LV_TEXT_ALIGN_RIGHT, 112);
    ui.home_runs       = make_label(ui.home_score_clip, &inter_bold_84, COL_TEXT, 0, 4,   "5", LV_TEXT_ALIGN_RIGHT, 112);
    set_visible(ui.home_runs_old, false);

    // Pre-Game footer tucked on master bottom rail (cap 270..282)
    ui.left_footer = make_label(ui.left_anchor, &inter_medium_16, COL_MUTED, 22, 266, "", LV_TEXT_ALIGN_LEFT, 244);
}

static void build_state_live(lv_obj_t* viewport) {
    ui.st_live = make_box(viewport, 0, 0, UI_WIDTH - 279, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);

    // Center Zone: x_rel = 0..209 (global 279..488), centered around x_rel = 104
    make_hairline_v(ui.st_live, 209, 20, 280);

    // Top rail locked to Col 3 (both inter_bold_28 at y=24 -> exact cap-top y=32, baseline y=53!)
    ui.live_inning = make_label(ui.st_live, &inter_bold_28, COL_TEXT, 4, 24, "▼ 7TH", LV_TEXT_ALIGN_CENTER, 200);

    // 3-base floating rotated squares canvas (148x92, centered at x=30..178)
    s_bases_buf = (uint16_t*)heap_caps_malloc((size_t)kBasesW * kBasesH * sizeof(uint16_t), MALLOC_CAP_SPIRAM);
    s_bases_canvas = lv_canvas_create(ui.st_live);
    lv_canvas_set_buffer(s_bases_canvas, s_bases_buf, kBasesW, kBasesH, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(s_bases_canvas, 30, 78);
    redraw_bases_internal(false, false, false, -1);

    // 3 small flat circular out dots (cy=194)
    for (int i = 0; i < 3; ++i) {
        ui.live_out_dots[i] = make_box(ui.st_live, kOutDotCenters[i].cx - 7, kOutDotCenters[i].cy - 7, 14, 14, COL_OUT_OFF);
        lv_obj_set_style_radius(ui.live_out_dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_user_data(ui.live_out_dots[i], (void*)(intptr_t)i);
    }

    // Tabular ball-strike count: exact same inter_semibold_34 & baseline (y=259) as Col 3 MPH!
    ui.live_count = make_label(ui.st_live, &inter_semibold_34, COL_TEXT, 4, 224, "3-2", LV_TEXT_ALIGN_CENTER, 200);

    // Subtle No-Hitter / Perfect Game flat hairline pill tucked under count (hidden unless active)
    ui.live_nh_pill = make_box(ui.st_live, 12, 276, 185, 28, COL_STRIP);
    lv_obj_set_style_border_width(ui.live_nh_pill, 1, 0);
    lv_obj_set_style_border_color(ui.live_nh_pill, lv_color_hex(COL_BASE_ON), 0);
    ui.live_nh_lbl = make_label(ui.live_nh_pill, &inter_medium_16, COL_BASE_ON, 0, 5,
                                "NO-HITTER", LV_TEXT_ALIGN_CENTER, 183);
    set_visible(ui.live_nh_pill, false);

    // Right Zone: x_rel = 210..541 (global 489..820; content 226..525, w=299)
    // Pitcher row: baseline-locked at y=53 (cap-top y=32 matches Col 1 bar & Col 2 inning!)
    make_label(ui.st_live, &inter_semibold_18, COL_MUTED, 226, 35, "P");
    ui.live_p_name  = make_label(ui.st_live, &inter_bold_28, COL_TEXT, 250, 24, "CROCHET", LV_TEXT_ALIGN_LEFT, 194);
    ui.live_p_count = make_label(ui.st_live, &inter_bold_24, COL_SUB,  444, 29, "88P", LV_TEXT_ALIGN_RIGHT, 81);
    ui.live_p_sub   = make_label(ui.st_live, &inter_medium_20, COL_SUB, 250, 60, "6.1 IP · 8 K", LV_TEXT_ALIGN_LEFT, 275);

    make_hairline_h(ui.st_live, 226, 102, 299);

    // Batter row: baseline-locked at y=144
    make_label(ui.st_live, &inter_semibold_18, COL_MUTED, 226, 126, "AB");
    ui.live_b_name  = make_label(ui.st_live, &inter_bold_28, COL_TEXT, 260, 115, "JUDGE", LV_TEXT_ALIGN_LEFT, 160);
    ui.live_b_today = make_label(ui.st_live, &inter_semibold_22, COL_TEXT, 420, 121, "2-3, HR", LV_TEXT_ALIGN_RIGHT, 105);
    ui.live_b_sub   = make_label(ui.st_live, &inter_medium_20, COL_SUB, 260, 151, ".318 · 42 HR", LV_TEXT_ALIGN_LEFT, 265);

    // Flat charcoal telemetry strip (y=212..284 -> matches Col 1 bottom rail 284; baseline 259 matches Col 2 count!)
    ui.live_strip       = make_box(ui.st_live, 226, 212, 299, 72, COL_STRIP);
    ui.live_strip_inner = make_box(ui.live_strip, 0, 0, 299, 72, COL_STRIP, LV_OPA_TRANSP);
    ui.live_speed       = make_label(ui.live_strip_inner, &inter_semibold_34, COL_TEXT, 14, 12, "98.2");
    ui.live_unit        = make_label(ui.live_strip_inner, &inter_semibold_18, COL_SUB,  96, 29, "MPH");
    ui.live_pitch_type  = make_label(ui.live_strip_inner, &inter_bold_24, 0xEF4444, 148, 23, "4-SEAM", LV_TEXT_ALIGN_RIGHT, 137);
    ui.live_fallback    = make_label(ui.live_strip_inner, &inter_semibold_22, COL_TEXT, 14, 21, "", LV_TEXT_ALIGN_LEFT, 271);
    set_visible(ui.live_fallback, false);
}

static void build_state_between(lv_obj_t* viewport) {
    ui.st_between = make_box(viewport, 0, 0, UI_WIDTH - 279, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);

    // Top row: cap-top y=32 aligned with Col 1 away_bar; bottom strip ends on rail y=284!
    ui.btw_inning  = make_label(ui.st_between, &inter_bold_46, COL_BASE_ON, 26, 21, "MID 7TH", LV_TEXT_ALIGN_LEFT, 250);
    ui.btw_due_hdr = make_label(ui.st_between, &inter_bold_24, COL_TEXT,   276, 36, "DUE UP · NYY", LV_TEXT_ALIGN_RIGHT, 240);

    make_hairline_h(ui.st_between, 26, 80, 490);

    // Spacious 3-column Due Up showcase (slot, bold name, today's line, season context)
    for (int i = 0; i < 3; ++i) {
        int32_t col_x = 26 + i * 168;
        if (i > 0) make_hairline_v(ui.st_between, col_x - 11, 96, 108);
        ui.btw_due_slot[i]   = make_label(ui.st_between, &inter_semibold_18, COL_MUTED, col_x, 94,  "#2", LV_TEXT_ALIGN_LEFT, 152);
        ui.btw_due_name[i]   = make_label(ui.st_between, &inter_bold_24,     COL_TEXT,  col_x, 121, "JUDGE", LV_TEXT_ALIGN_LEFT, 152);
        ui.btw_due_line[i]   = make_label(ui.st_between, &inter_medium_20,   COL_SUB,   col_x, 155, "2-3, HR", LV_TEXT_ALIGN_LEFT, 152);
        ui.btw_due_season[i] = make_label(ui.st_between, &inter_medium_16,   COL_MUTED, col_x, 185, ".318 · 42 HR", LV_TEXT_ALIGN_LEFT, 152);
    }

    // Grounded current-pitcher strip at bottom (y=218..284 -> matches Col 1 bottom rail 284!)
    lv_obj_t* strip = make_box(ui.st_between, 26, 218, 490, 66, COL_STRIP);
    ui.btw_p_bar    = make_box(strip, 0, 0, 4, 66, 0xFFFFFF);
    make_label(strip, &inter_medium_16, COL_MUTED, 18, 9, "PITCHING");
    ui.btw_nh_lbl   = make_label(strip, &inter_medium_16, COL_BASE_ON, 264, 9, "", LV_TEXT_ALIGN_RIGHT, 210);
    set_visible(ui.btw_nh_lbl, false);
    ui.btw_p_name   = make_label(strip, &inter_bold_24,   COL_TEXT, 18,  32, "LHP CROCHET", LV_TEXT_ALIGN_LEFT, 244);
    ui.btw_p_stats  = make_label(strip, &inter_medium_20, COL_SUB,  264, 34, "6.0 IP · 82P · 7 K", LV_TEXT_ALIGN_RIGHT, 210);
}

static void build_state_pregame(lv_obj_t* viewport) {
    ui.st_pregame = make_box(viewport, 0, 0, UI_WIDTH - 279, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);

    make_hairline_v(ui.st_pregame, 229, 20, 280);

    // Center & Right columns share IDENTICAL 18px semibold kickers at y=27 (cap-top y=32!)
    // AND share the exact same y=160 mid-screen horizontal hairline on Regular Season!
    ui.pre_kicker    = make_label(ui.st_pregame, &inter_semibold_18, COL_MUTED, 6, 27, "FIRST PITCH", LV_TEXT_ALIGN_CENTER, 216);
    ui.pre_time      = make_label(ui.st_pregame, &inter_semibold_34, COL_TEXT,  6, 62, "4:05 PM", LV_TEXT_ALIGN_CENTER, 216);
    ui.pre_countdown = make_label(ui.st_pregame, &inter_bold_24, COL_BASE_ON,   6, 112, "IN 1H 24M", LV_TEXT_ALIGN_CENTER, 216);

    make_hairline_h(ui.st_pregame, 24, 160, 180);

    ui.pre_venue_lbl   = make_label(ui.st_pregame, &inter_semibold_18, COL_TEXT,  8, 182, "YANKEE STADIUM", LV_TEXT_ALIGN_CENTER, 212);
    ui.pre_weather_lbl = make_label(ui.st_pregame, &inter_medium_16,   COL_SUB,   8, 220, "74°F · MOSTLY SUNNY", LV_TEXT_ALIGN_CENTER, 212);
    ui.pre_tv_lbl      = make_label(ui.st_pregame, &inter_semibold_18, COL_MUTED, 8, 256, "YES", LV_TEXT_ALIGN_CENTER, 212);

    // Right Zone: Matched header y=27 (cap-top y=32), hero pitcher aligned with 4:05 PM, shared divider y=160!
    ui.pre_prob_hdr   = make_label(ui.st_pregame, &inter_semibold_18, COL_MUTED, 248, 27, "PROBABLE PITCHERS");

    ui.pre_away_tri   = make_label(ui.st_pregame, &inter_semibold_18, COL_MUTED, 248, 77, "BOS", LV_TEXT_ALIGN_LEFT, 48);
    ui.pre_away_p     = make_label(ui.st_pregame, &inter_bold_28,     COL_TEXT,  300, 66, "LHP CROCHET", LV_TEXT_ALIGN_LEFT, 226);
    ui.pre_away_p_sub = make_label(ui.st_pregame, &inter_medium_20,   COL_SUB,   300, 112, "11-5 · 3.08 ERA", LV_TEXT_ALIGN_LEFT, 226);

    ui.pre_prob_div   = make_hairline_h(ui.st_pregame, 248, 160, 278);

    ui.pre_home_tri   = make_label(ui.st_pregame, &inter_semibold_18, COL_MUTED, 248, 197, "NYY", LV_TEXT_ALIGN_LEFT, 48);
    ui.pre_home_p     = make_label(ui.st_pregame, &inter_bold_28,     COL_TEXT,  300, 186, "RHP COLE", LV_TEXT_ALIGN_LEFT, 226);
    ui.pre_home_p_sub = make_label(ui.st_pregame, &inter_medium_20,   COL_SUB,   300, 232, "12-4 · 2.86 ERA", LV_TEXT_ALIGN_LEFT, 226);

    ui.pre_st_strip  = make_box(ui.st_pregame, 248, 236, 278, 48, COL_STRIP);
    make_label(ui.pre_st_strip, &inter_medium_16, COL_MUTED, 14, 15, "OPENING DAY");
    ui.pre_st_od_val = make_label(ui.pre_st_strip, &inter_semibold_18, COL_BASE_ON, 138, 14, "18D 04H", LV_TEXT_ALIGN_RIGHT, 126);
}

static void build_state_postgame(lv_obj_t* viewport) {
    ui.st_postgame = make_box(viewport, 0, 0, UI_WIDTH - 279, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);

    ui.post_final   = make_label(ui.st_postgame, &inter_semibold_34, COL_TEXT, 25, 28, "FINAL", LV_TEXT_ALIGN_LEFT, 190);
    ui.post_summary = make_label(ui.st_postgame, &inter_semibold_18, COL_MUTED, 185, 38, "", LV_TEXT_ALIGN_RIGHT, 332);

    make_hairline_h(ui.st_postgame, 25, 84, 492);

    lv_obj_t* dec_row = make_box(ui.st_postgame, 25, 102, 492, 34, COL_BG, LV_OPA_TRANSP);
    lv_obj_set_layout(dec_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(dec_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dec_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(dec_row, 22, 0);

    auto make_dec_item = [&](const char* tag, uint32_t tag_col, lv_obj_t*& grp_out, lv_obj_t*& val_out) {
        grp_out = make_box(dec_row, 0, 0, LV_SIZE_CONTENT, 30, COL_BG, LV_OPA_TRANSP);
        lv_obj_set_layout(grp_out, LV_LAYOUT_FLEX);
        lv_obj_set_flex_flow(grp_out, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(grp_out, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(grp_out, 6, 0);
        make_label(grp_out, &inter_semibold_18, tag_col, 0, 0, tag);
        val_out = make_label(grp_out, &inter_semibold_18, COL_TEXT, 0, 0, "");
    };
    make_dec_item("W",  COL_WIN,  ui.post_dec_w_grp,  ui.post_dec_w_val);
    make_dec_item("L",  COL_LOSS, ui.post_dec_l_grp,  ui.post_dec_l_val);
    make_dec_item("SV", COL_SAVE, ui.post_dec_sv_grp, ui.post_dec_sv_val);

    make_hairline_h(ui.st_postgame, 25, 148, 492);

    make_label(ui.st_postgame, &inter_medium_16, COL_MUTED, 25, 164, "KEY PERFORMERS");
    make_hairline_v(ui.st_postgame, 268, 198, 92);

    for (int i = 0; i < 2; ++i) {
        int32_t bx = (i == 0) ? 25 : 288;
        ui.post_perf_name[i] = make_label(ui.st_postgame, &inter_bold_24, COL_TEXT, bx, 196, "", LV_TEXT_ALIGN_LEFT, 232);
        ui.post_perf_line[i] = make_label(ui.st_postgame, &inter_semibold_18, COL_TEXT, bx, 232, "", LV_TEXT_ALIGN_LEFT, 232);
        ui.post_perf_sub[i]  = make_label(ui.st_postgame, &inter_medium_16, COL_MUTED, bx, 262, "", LV_TEXT_ALIGN_LEFT, 232);
    }
}

static void build_state_offday(lv_obj_t* scr) {
    ui.st_offday = make_box(scr, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);

    ui.off_bar = make_box(ui.st_offday, 0, 32, 4, 108, 0xFFFFFF);
    make_label(ui.st_offday, &inter_medium_16, COL_MUTED, 22, 30, "OFF DAY");
    ui.off_tri = make_label(ui.st_offday, &inter_bold_46, COL_TEXT, 22, 54, "NYY");
    ui.off_rec = make_label(ui.st_offday, &inter_semibold_22, COL_MUTED, 22, 112, "64-41 · W3", LV_TEXT_ALIGN_LEFT, 276);

    make_hairline_h(ui.st_offday, 22, 156, 276);
    make_label(ui.st_offday, &inter_medium_16, COL_MUTED, 22, 172, "NEXT GAME");
    ui.off_next_opp = make_label(ui.st_offday, &inter_bold_24, COL_TEXT, 22, 200, "VS BOS", LV_TEXT_ALIGN_LEFT, 276);
    ui.off_next_dt  = make_label(ui.st_offday, &inter_semibold_18, COL_BASE_ON, 22, 234, "TOMORROW · 4:05 PM", LV_TEXT_ALIGN_LEFT, 276);
    ui.off_next_det = make_label(ui.st_offday, &inter_medium_16, COL_MUTED, 22, 266, "FRIED VS BELLO", LV_TEXT_ALIGN_LEFT, 276);

    make_hairline_v(ui.st_offday, 320, 20, 280);

    ui.off_div_hdr = make_label(ui.st_offday, &inter_medium_16, COL_MUTED, 346, 28, "AL EAST", LV_TEXT_ALIGN_LEFT, 130);
    make_label(ui.st_offday, &inter_medium_16, COL_MUTED, 466, 28, "W-L",  LV_TEXT_ALIGN_RIGHT, 84);
    make_label(ui.st_offday, &inter_medium_16, COL_MUTED, 558, 28, "GB",   LV_TEXT_ALIGN_RIGHT, 68);
    make_label(ui.st_offday, &inter_medium_16, COL_MUTED, 636, 28, "L10",  LV_TEXT_ALIGN_RIGHT, 74);
    make_label(ui.st_offday, &inter_medium_16, COL_MUTED, 720, 28, "STRK", LV_TEXT_ALIGN_RIGHT, 76);
    make_hairline_h(ui.st_offday, 346, 56, 450);

    for (int i = 0; i < 5; ++i) {
        int32_t ry = 70 + i * 47;
        if (i > 0) make_hairline_h(ui.st_offday, 346, ry - 8, 450);
        ui.off_row_tick[i] = make_box(ui.st_offday, 336, ry + 3, 3, 24, 0xFFFFFF);
        ui.off_row_tri[i]  = make_label(ui.st_offday, &inter_semibold_22, COL_DIM, 346, ry,     "", LV_TEXT_ALIGN_LEFT,  100);
        ui.off_row_wl[i]   = make_label(ui.st_offday, &inter_medium_20,   COL_DIM, 466, ry + 2, "", LV_TEXT_ALIGN_RIGHT, 84);
        ui.off_row_gb[i]   = make_label(ui.st_offday, &inter_medium_20,   COL_DIM, 558, ry + 2, "", LV_TEXT_ALIGN_RIGHT, 68);
        ui.off_row_l10[i]  = make_label(ui.st_offday, &inter_medium_20,   COL_DIM, 636, ry + 2, "", LV_TEXT_ALIGN_RIGHT, 74);
        ui.off_row_strk[i] = make_label(ui.st_offday, &inter_medium_20,   COL_DIM, 720, ry + 2, "", LV_TEXT_ALIGN_RIGHT, 76);
    }
}

static void build_state_st_offday(lv_obj_t* scr) {
    ui.st_st_offday = make_box(scr, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);

    ui.sto_bar = make_box(ui.st_st_offday, 0, 32, 4, 92, 0xFFFFFF);
    make_label(ui.st_st_offday, &inter_medium_16, COL_MUTED, 22, 32, "SPRING TRAINING · OFF DAY");
    ui.sto_tri = make_label(ui.st_st_offday, &inter_bold_46, COL_TEXT, 22, 62, "NYY");

    make_hairline_h(ui.st_st_offday, 22, 140, 296);
    make_label(ui.st_st_offday, &inter_medium_16, COL_MUTED, 22, 158, "NEXT ST GAME");
    ui.sto_next_opp   = make_label(ui.st_st_offday, &inter_bold_24, COL_TEXT, 22, 188, "VS BOS", LV_TEXT_ALIGN_LEFT, 296);
    ui.sto_next_dt    = make_label(ui.st_st_offday, &inter_semibold_18, COL_BASE_ON, 22, 224, "", LV_TEXT_ALIGN_LEFT, 296);
    ui.sto_next_venue = make_label(ui.st_st_offday, &inter_medium_16, COL_MUTED, 22, 256, "", LV_TEXT_ALIGN_LEFT, 296);

    make_hairline_v(ui.st_st_offday, 340, 20, 280);

    make_label(ui.st_st_offday, &inter_medium_16, COL_MUTED, 350, 38, "COUNTDOWN TO OPENING DAY", LV_TEXT_ALIGN_CENTER, 460);

    ui.sto_dd = make_label(ui.st_st_offday, &inter_bold_84, COL_TEXT, 376, 98, "18", LV_TEXT_ALIGN_CENTER, 120);
    make_label(ui.st_st_offday, &inter_bold_84, COL_BASE_OFF, 496, 92, ":", LV_TEXT_ALIGN_CENTER, 28);
    ui.sto_hh = make_label(ui.st_st_offday, &inter_bold_84, COL_TEXT, 524, 98, "04", LV_TEXT_ALIGN_CENTER, 120);
    make_label(ui.st_st_offday, &inter_bold_84, COL_BASE_OFF, 644, 92, ":", LV_TEXT_ALIGN_CENTER, 28);
    ui.sto_mm = make_label(ui.st_st_offday, &inter_bold_84, COL_TEXT, 672, 98, "15", LV_TEXT_ALIGN_CENTER, 120);

    make_label(ui.st_st_offday, &inter_medium_16, COL_MUTED, 376, 190, "DAYS", LV_TEXT_ALIGN_CENTER, 120);
    make_label(ui.st_st_offday, &inter_medium_16, COL_MUTED, 524, 190, "HRS",  LV_TEXT_ALIGN_CENTER, 120);
    make_label(ui.st_st_offday, &inter_medium_16, COL_MUTED, 672, 190, "MIN",  LV_TEXT_ALIGN_CENTER, 120);

    ui.sto_od_footer = make_label(ui.st_st_offday, &inter_semibold_18, COL_MUTED, 356, 248, "", LV_TEXT_ALIGN_CENTER, 448);
}

static void build_state_offseason(lv_obj_t* scr) {
    ui.st_offseason = make_box(scr, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);

    // Shared 4px team accent bar on far left edge
    ui.os_bar = make_box(ui.st_offseason, 0, 32, 4, 256, 0xFFFFFF);

    // Sub-view A: Giant Centered Countdown (shown <= 30 days to Spring Training or when clock disabled)
    ui.os_countdown_grp = make_box(ui.st_offseason, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);
    ui.os_sublabel = make_label(ui.os_countdown_grp, &inter_bold_24, COL_TEXT, 20, 24,
                                "COUNTDOWN TO SPRING TRAINING", LV_TEXT_ALIGN_CENTER, 780);
    make_hairline_h(ui.os_countdown_grp, 162, 64, 496);

    // Centered giant tabular countdown (exact symmetry: 162..658 around center 410)
    ui.os_ddd = make_label(ui.os_countdown_grp, &inter_bold_84, COL_TEXT,     162, 82, "83", LV_TEXT_ALIGN_CENTER, 148);
    make_label(ui.os_countdown_grp,             &inter_bold_84, COL_BASE_OFF, 310, 76, ":",  LV_TEXT_ALIGN_CENTER, 26);
    ui.os_hh  = make_label(ui.os_countdown_grp, &inter_bold_84, COL_TEXT,     336, 82, "11", LV_TEXT_ALIGN_CENTER, 148);
    make_label(ui.os_countdown_grp,             &inter_bold_84, COL_BASE_OFF, 484, 76, ":",  LV_TEXT_ALIGN_CENTER, 26);
    ui.os_mm  = make_label(ui.os_countdown_grp, &inter_bold_84, COL_TEXT,     510, 82, "24", LV_TEXT_ALIGN_CENTER, 148);

    make_label(ui.os_countdown_grp, &inter_medium_16, COL_MUTED, 162, 176, "DAYS", LV_TEXT_ALIGN_CENTER, 148);
    make_label(ui.os_countdown_grp, &inter_medium_16, COL_MUTED, 336, 176, "HRS",  LV_TEXT_ALIGN_CENTER, 148);
    make_label(ui.os_countdown_grp, &inter_medium_16, COL_MUTED, 510, 176, "MIN",  LV_TEXT_ALIGN_CENTER, 148);

    // Centered game info directly below countdown
    make_hairline_h(ui.os_countdown_grp, 162, 210, 496);
    ui.os_matchup    = make_label(ui.os_countdown_grp, &inter_bold_24,   COL_TEXT, 40, 228, "NYY @ TOR", LV_TEXT_ALIGN_CENTER, 740);
    ui.os_date_venue = make_label(ui.os_countdown_grp, &inter_medium_20, COL_SUB,  40, 264, "FEB 19 · TD BALLPARK", LV_TEXT_ALIGN_CENTER, 740);

    // Sub-view B: Swiss Minimalist Off-Season Desk Clock (shown > 30 days out, auto-shifts to Countdown at 30d)
    ui.os_clock_grp = make_box(ui.st_offseason, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);
    ui.os_clk_date = make_label(ui.os_clock_grp, &inter_semibold_22, COL_SUB, 40, 34,
                                "SATURDAY · NOV 28", LV_TEXT_ALIGN_CENTER, 740);

    ui.os_clk_time = lv_label_create(ui.os_clock_grp);
    lv_obj_remove_style_all(ui.os_clk_time);
    lv_obj_set_style_text_font(ui.os_clk_time, &inter_bold_84, 0);
    lv_obj_set_style_text_color(ui.os_clk_time, lv_color_hex(COL_TEXT), 0);
    lv_label_set_text(ui.os_clk_time, "6:24");
    lv_obj_align(ui.os_clk_time, LV_ALIGN_TOP_MID, -22, 100);

    ui.os_clk_ampm = lv_label_create(ui.os_clock_grp);
    lv_obj_remove_style_all(ui.os_clk_ampm);
    lv_obj_set_style_text_font(ui.os_clk_ampm, &inter_bold_28, 0);
    lv_obj_set_style_text_color(ui.os_clk_ampm, lv_color_hex(COL_MUTED), 0);
    lv_label_set_text(ui.os_clk_ampm, "PM");
    lv_obj_align_to(ui.os_clk_ampm, ui.os_clk_time, LV_ALIGN_OUT_RIGHT_BOTTOM, 14, -14);

    ui.os_clk_st_days = make_label(ui.os_clock_grp, &inter_bold_24, COL_TEXT, 40, 224,
                                   "SPRING TRAINING IN 83 DAYS", LV_TEXT_ALIGN_CENTER, 740);
    ui.os_clk_st_sub  = make_label(ui.os_clock_grp, &inter_medium_20, COL_MUTED, 40, 260,
                                   "NYY @ TOR · FEB 19 · TD BALLPARK", LV_TEXT_ALIGN_CENTER, 740);
    set_visible(ui.os_clock_grp, false);
}

static void info_dismiss_timer_cb(lv_timer_t* t) {
    (void)t;
    s_info_timer = nullptr;
    s_info_visible = false;
    if (!ui.info_card) return;
    lv_anim_delete(ui.info_card, exec_set_w);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, ui.info_card);
    lv_anim_set_exec_cb(&a, exec_set_w);
    lv_anim_set_values(&a, lv_obj_get_width(ui.info_card), 0);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, [](lv_anim_t* an) {
        lv_obj_set_hidden((lv_obj_t*)an->var, true);
    });
    lv_anim_start(&a);
}

static void build_utility_states(lv_obj_t* scr) {
    ui.st_boot = make_box(scr, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_COVER);
    make_label(ui.st_boot, &inter_bold_46, COL_TEXT, 0, 92, "MLB SCOREBUG", LV_TEXT_ALIGN_CENTER, UI_WIDTH);
    ui.boot_label = make_label(ui.st_boot, &inter_semibold_18, COL_MUTED, 0, 162, "CONNECTING TO WI-FI...", LV_TEXT_ALIGN_CENTER, UI_WIDTH);
    ui.boot_err_label = make_label(ui.st_boot, &inter_semibold_18, COL_MUTED, 0, 204, "", LV_TEXT_ALIGN_CENTER, UI_WIDTH);
    set_visible(ui.boot_err_label, false);
    ui.boot_ver_label = make_label(ui.st_boot, &inter_medium_16, COL_DIM, 0, 278, "v" FW_VERSION, LV_TEXT_ALIGN_CENTER, UI_WIDTH);

    // Captive Portal Setup Screen: Scannable Wi-Fi QR Code on left + clear 2-step guide on right
    ui.st_portal = make_box(scr, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_COVER);
    lv_obj_t* qr_frame = make_box(ui.st_portal, 66, 56, 208, 208, 0xFFFFFF);
    ui.portal_qr = lv_qrcode_create(qr_frame);
    lv_qrcode_set_size(ui.portal_qr, 184);
    lv_qrcode_set_dark_color(ui.portal_qr, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(ui.portal_qr, lv_color_hex(0xFFFFFF));
    static const char kWifiQr[] = "WIFI:T:nopass;S:Scorebug-Setup;;";
    lv_qrcode_update(ui.portal_qr, kWifiQr, strlen(kWifiQr));
    lv_obj_center(ui.portal_qr);

    make_label(ui.st_portal, &inter_semibold_18, COL_MUTED,   314, 50,  "SCOREBUG SETUP", LV_TEXT_ALIGN_LEFT, 470);
    make_label(ui.st_portal, &inter_medium_20,   COL_SUB,     314, 84,  "1. SCAN QR OR JOIN WI-FI", LV_TEXT_ALIGN_LEFT, 470);
    make_label(ui.st_portal, &inter_semibold_34, COL_TEXT,    314, 112, "SCOREBUG-SETUP", LV_TEXT_ALIGN_LEFT, 470);
    make_label(ui.st_portal, &inter_medium_20,   COL_SUB,     314, 168, "2. OPEN SETUP PAGE", LV_TEXT_ALIGN_LEFT, 470);
    make_label(ui.st_portal, &inter_bold_28,     COL_BASE_ON, 314, 196, "192.168.4.1", LV_TEXT_ALIGN_LEFT, 470);
    make_label(ui.st_portal, &inter_medium_16,   COL_MUTED,   314, 246, "ENTER WI-FI & PICK YOUR TEAM IN ONE STEP", LV_TEXT_ALIGN_LEFT, 470);

    // First-Run Team & Timezone Onboarding Screen (only shown if Wi-Fi was provisioned via USB Improv)
    ui.st_setup_team = make_box(scr, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_COVER);
    make_box(ui.st_setup_team, 0, 32, 4, 256, 0xFFFFFF);
    lv_obj_t* setup_qr_frame = make_box(ui.st_setup_team, 62, 56, 208, 208, 0xFFFFFF);
    ui.setup_qr = lv_qrcode_create(setup_qr_frame);
    lv_qrcode_set_size(ui.setup_qr, 184);
    lv_qrcode_set_dark_color(ui.setup_qr, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(ui.setup_qr, lv_color_hex(0xFFFFFF));
    lv_obj_center(ui.setup_qr);

    make_label(ui.st_setup_team, &inter_semibold_22, COL_TEXT,  308, 52,  "WI-FI CONNECTED · 1 STEP LEFT", LV_TEXT_ALIGN_LEFT, 488);
    make_hairline_h(ui.st_setup_team, 308, 92, 476);
    make_label(ui.st_setup_team, &inter_medium_16,   COL_MUTED, 308, 112, "SCAN QR OR OPEN TO PICK YOUR TEAM", LV_TEXT_ALIGN_LEFT, 488);
    ui.setup_ip_url   = make_label(ui.st_setup_team, &inter_bold_24,   COL_BASE_ON, 308, 142, "http://192.168.1.10/setup", LV_TEXT_ALIGN_LEFT, 488);
    ui.setup_mdns_url = make_label(ui.st_setup_team, &inter_medium_20, COL_SUB,     308, 184, "http://scorebug.local/setup", LV_TEXT_ALIGN_LEFT, 488);
    make_label(ui.st_setup_team, &inter_medium_16,   COL_MUTED, 308, 240, "CHOOSE YOUR MLB TEAM & TIMEZONE TO LAUNCH", LV_TEXT_ALIGN_LEFT, 488);

    ui.st_ota = make_box(scr, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_COVER);
    ui.ota_title = make_label(ui.st_ota, &inter_semibold_34, COL_TEXT, 0, 96, "UPDATING FIRMWARE · 0%", LV_TEXT_ALIGN_CENTER, UI_WIDTH);
    ui.ota_bar = lv_bar_create(ui.st_ota);
    lv_obj_remove_style_all(ui.ota_bar);
    lv_obj_set_pos(ui.ota_bar, 160, 164);
    lv_obj_set_size(ui.ota_bar, 500, 8);
    lv_bar_set_range(ui.ota_bar, 0, 100);
    lv_bar_set_value(ui.ota_bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(ui.ota_bar, lv_color_hex(COL_DIV), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(ui.ota_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(ui.ota_bar, lv_color_hex(COL_TEXT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(ui.ota_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    ui.ota_sub = make_label(ui.st_ota, &inter_medium_16, COL_MUTED, 0, 198, "DO NOT UNPLUG POWER", LV_TEXT_ALIGN_CENTER, UI_WIDTH);

    ui.stale_badge = make_label(scr, &inter_medium_16, COL_MUTED, 540, 294, "OFFLINE · RECONNECTING", LV_TEXT_ALIGN_RIGHT, 264);
    set_visible(ui.stale_badge, false);

    // Persistent top-most overlay layer for kinetic event animations
    ui.overlay_layer = make_box(scr, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);
    set_visible(ui.overlay_layer, false);

    // Double-Tap Full-Screen Device Settings Screen (820x320 pure matte black Swiss layout)
    ui.info_card = make_box(scr, 0, 0, UI_WIDTH, UI_HEIGHT, COL_BG, LV_OPA_COVER);
    ui.info_bar  = make_box(ui.info_card, 0, 32, 4, 256, 0xFFFFFF);

    // Large scannable QR code on left (216x216 white quiet-zone frame centered vertically)
    lv_obj_t* info_qr_bg = make_box(ui.info_card, 58, 52, 216, 216, 0xFFFFFF);
    ui.info_qr = lv_qrcode_create(info_qr_bg);
    lv_qrcode_set_size(ui.info_qr, 192);
    lv_qrcode_set_dark_color(ui.info_qr, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(ui.info_qr, lv_color_hex(0xFFFFFF));
    lv_obj_center(ui.info_qr);

    // Bold, clean, full-size Swiss typography on right
    make_label(ui.info_card, &inter_semibold_34, COL_TEXT, 316, 52,  "SCOREBUG SETTINGS", LV_TEXT_ALIGN_LEFT, 472);
    make_label(ui.info_card, &inter_semibold_22, COL_SUB,  316, 98,  "SCAN OR OPEN URL",  LV_TEXT_ALIGN_LEFT, 472);
    make_hairline_h(ui.info_card, 316, 144, 460);
    ui.info_url  = make_label(ui.info_card, &inter_bold_28,     COL_TEXT, 316, 168, "yankees-scorebug.local", LV_TEXT_ALIGN_LEFT, 472);
    ui.info_meta = make_label(ui.info_card, &inter_semibold_22, COL_SUB,  316, 216, "192.168.1.10 · v1.0.0",  LV_TEXT_ALIGN_LEFT, 472);
    set_visible(ui.info_card, false);
}

void ui_init() {
    lv_obj_t* scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(scr, false);

    build_left_anchor(scr);
    ui.main_viewport = make_box(scr, 279, 0, UI_WIDTH - 279, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);
    build_state_live(ui.main_viewport);
    build_state_between(ui.main_viewport);
    build_state_pregame(ui.main_viewport);
    build_state_postgame(ui.main_viewport);
    build_state_offday(scr);
    build_state_st_offday(scr);
    build_state_offseason(scr);
    build_utility_states(scr);

    set_visible(ui.left_anchor, false);
    set_visible(ui.main_viewport, false);
    set_visible(ui.st_live, false);
    set_visible(ui.st_between, false);
    set_visible(ui.st_pregame, false);
    set_visible(ui.st_postgame, false);
    set_visible(ui.st_offday, false);
    set_visible(ui.st_st_offday, false);
    set_visible(ui.st_offseason, false);
    set_visible(ui.st_portal, false);
    set_visible(ui.st_setup_team, false);
    set_visible(ui.st_ota, false);
    set_visible(ui.st_boot, true);
}

// ---------- Ambient Animation Helpers ----------
void ui_pulse_team_bar(bool is_home) {
    lv_obj_t* bar = is_home ? ui.home_bar : ui.away_bar;
    if (!bar) return;
    lv_anim_delete(bar, exec_set_w);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, bar);
    lv_anim_set_exec_cb(&a, exec_set_w);
    lv_anim_set_values(&a, 4, 10);
    lv_anim_set_duration(&a, 200);
    lv_anim_set_playback_duration(&a, 280);
    lv_anim_set_playback_delay(&a, 140);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void ui_roll_score(bool is_home, int new_val, bool animate) {
    lv_obj_t* cur_lbl = is_home ? ui.home_runs : ui.away_runs;
    lv_obj_t* old_lbl = is_home ? ui.home_runs_old : ui.away_runs_old;
    int& prev_ref = is_home ? s_prev_home_runs : s_prev_away_runs;

    char new_txt[8];
    snprintf(new_txt, sizeof(new_txt), "%d", new_val);

    lv_anim_delete(cur_lbl, exec_set_y);
    lv_anim_delete(old_lbl, exec_set_y);

    if (!animate || prev_ref < 0 || prev_ref == new_val) {
        lv_label_set_text(cur_lbl, new_txt);
        lv_obj_set_y(cur_lbl, 4);
        set_visible(old_lbl, false);
        prev_ref = new_val;
        return;
    }

    char old_txt[8];
    snprintf(old_txt, sizeof(old_txt), "%d", prev_ref);
    lv_label_set_text(old_lbl, old_txt);
    lv_obj_set_style_text_color(old_lbl, lv_obj_get_style_text_color(cur_lbl, LV_PART_MAIN), 0);
    lv_label_set_text(cur_lbl, new_txt);
    set_visible(old_lbl, true);

    lv_anim_t a_old;
    lv_anim_init(&a_old);
    lv_anim_set_var(&a_old, old_lbl);
    lv_anim_set_exec_cb(&a_old, exec_set_y);
    lv_anim_set_values(&a_old, 4, -72);
    lv_anim_set_duration(&a_old, 300);
    lv_anim_set_path_cb(&a_old, lv_anim_path_ease_out);
    lv_anim_start(&a_old);

    lv_anim_t a_new;
    lv_anim_init(&a_new);
    lv_anim_set_var(&a_new, cur_lbl);
    lv_anim_set_exec_cb(&a_new, exec_set_y);
    lv_anim_set_values(&a_new, 74, 4);
    lv_anim_set_duration(&a_new, 300);
    lv_anim_set_path_cb(&a_new, lv_anim_path_overshoot);
    lv_anim_start(&a_new);

    prev_ref = new_val;
}

void ui_flash_base(int base_num_1_to_3) {
    if (base_num_1_to_3 < 1 || base_num_1_to_3 > 3) return;
    if (s_base_flash_timer) {
        lv_timer_delete(s_base_flash_timer);
        s_base_flash_timer = nullptr;
    }
    s_base_flash_idx = base_num_1_to_3;
    redraw_bases_internal(s_base_on[0], s_base_on[1], s_base_on[2], s_base_flash_idx);
    s_base_flash_timer = lv_timer_create(base_flash_timer_cb, 450, nullptr);
    lv_timer_set_repeat_count(s_base_flash_timer, 1);
}

void ui_slide_in_postgame() {
    if (!ui.st_postgame || lv_obj_is_hidden(ui.st_postgame)) return;
    lv_anim_delete(ui.st_postgame, exec_set_x);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, ui.st_postgame);
    lv_anim_set_exec_cb(&a, exec_set_x);
    lv_anim_set_values(&a, UI_WIDTH - 279, 0);
    lv_anim_set_duration(&a, 360);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

static void slide_in_panel(lv_obj_t* panel) {
    if (!panel) return;
    lv_anim_delete(panel, exec_set_x);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, panel);
    lv_anim_set_exec_cb(&a, exec_set_x);
    lv_anim_set_values(&a, 280, 0);
    lv_anim_set_duration(&a, 300);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void ui_cancel_ambient_anims() {
    if (s_base_flash_timer) {
        lv_timer_delete(s_base_flash_timer);
        s_base_flash_timer = nullptr;
        s_base_flash_idx = -1;
    }
    if (ui.away_bar) { lv_anim_delete(ui.away_bar, nullptr); lv_obj_set_width(ui.away_bar, 4); }
    if (ui.home_bar) { lv_anim_delete(ui.home_bar, nullptr); lv_obj_set_width(ui.home_bar, 4); }
    if (ui.away_runs) { lv_anim_delete(ui.away_runs, nullptr); lv_obj_set_y(ui.away_runs, 4); }
    if (ui.away_runs_old) { lv_anim_delete(ui.away_runs_old, nullptr); set_visible(ui.away_runs_old, false); }
    if (ui.home_runs) { lv_anim_delete(ui.home_runs, nullptr); lv_obj_set_y(ui.home_runs, 4); }
    if (ui.home_runs_old) { lv_anim_delete(ui.home_runs_old, nullptr); set_visible(ui.home_runs_old, false); }
    if (ui.live_strip_inner) { lv_anim_delete(ui.live_strip_inner, nullptr); lv_obj_set_x(ui.live_strip_inner, 0); }
    if (ui.st_live) { lv_anim_delete(ui.st_live, nullptr); lv_obj_set_x(ui.st_live, 0); }
    if (ui.st_between) { lv_anim_delete(ui.st_between, nullptr); lv_obj_set_x(ui.st_between, 0); }
    if (ui.st_postgame) { lv_anim_delete(ui.st_postgame, nullptr); lv_obj_set_x(ui.st_postgame, 0); }
}

static void update_left_anchor(const ScorebugSnapshot& s, bool animate) {
    bool is_pre      = (s.state == STATE_PREGAME);
    bool show_scores = !is_pre;
    bool show_he     = (s.state == STATE_BETWEEN || s.state == STATE_POSTGAME);
    bool dim_away = false, dim_home = false;
    if (s.state == STATE_POSTGAME && s.away_runs != s.home_runs) {
        dim_away = (s.away_runs < s.home_runs);
        dim_home = (s.home_runs < s.away_runs);
    }

    // Exact 64px optical lockup centered inside each row bar (flush top & bottom with 84px score!)
    if (is_pre) {
        // Away bar y=32..122 (h=90, ink 45..109); Home bar y=152..242 (h=90, ink 165..229); footer y=266
        lv_obj_set_pos(ui.away_bar, 0, 32);  lv_obj_set_height(ui.away_bar, 90);
        lv_obj_set_y(ui.away_tri, 34);       lv_obj_set_y(ui.away_sub, 86);
        lv_obj_set_pos(ui.home_bar, 0, 152); lv_obj_set_height(ui.home_bar, 90);
        lv_obj_set_y(ui.home_tri, 154);      lv_obj_set_y(ui.home_sub, 206);
    } else {
        // Away bar y=32..128 (h=96, ink 48..112); Home bar y=188..284 (h=96, ink 204..268)
        lv_obj_set_pos(ui.away_bar, 0, 32);  lv_obj_set_height(ui.away_bar, 96);
        lv_obj_set_y(ui.away_tri, 37);       lv_obj_set_y(ui.away_sub, 89);
        lv_obj_set_pos(ui.home_bar, 0, 188); lv_obj_set_height(ui.home_bar, 96);
        lv_obj_set_y(ui.home_tri, 193);      lv_obj_set_y(ui.home_sub, 245);
    }

    // Away row
    lv_obj_set_style_bg_color(ui.away_bar, dim_away ? dim_color_40(s.away_accent) : lv_color_hex(s.away_accent), 0);
    lv_obj_set_style_text_color(ui.away_tri, lv_color_hex(dim_away ? COL_DIM : COL_TEXT), 0);
    lv_obj_set_style_text_color(ui.away_runs, lv_color_hex(dim_away ? COL_DIM : COL_TEXT), 0);
    lv_obj_set_style_text_color(ui.away_sub, lv_color_hex(dim_away ? COL_DIM : COL_SUB), 0);
    lv_label_set_text(ui.away_tri, s.away_tri);

    char sub_buf[24];
    if (show_he) {
        snprintf(sub_buf, sizeof(sub_buf), "%dH  %dE", s.away_hits, s.away_errors);
        lv_label_set_text(ui.away_sub, sub_buf);
    } else {
        lv_label_set_text(ui.away_sub, s.away_record);
    }

    set_visible(ui.away_score_clip, show_scores);
    if (show_scores) {
        bool roll = animate && (s_prev_state == STATE_LIVE || s_prev_state == STATE_BETWEEN);
        ui_roll_score(false, s.away_runs, roll);
    }

    // Home row
    lv_obj_set_style_bg_color(ui.home_bar, dim_home ? dim_color_40(s.home_accent) : lv_color_hex(s.home_accent), 0);
    lv_obj_set_style_text_color(ui.home_tri, lv_color_hex(dim_home ? COL_DIM : COL_TEXT), 0);
    lv_obj_set_style_text_color(ui.home_runs, lv_color_hex(dim_home ? COL_DIM : COL_TEXT), 0);
    lv_obj_set_style_text_color(ui.home_sub, lv_color_hex(dim_home ? COL_DIM : COL_SUB), 0);
    lv_label_set_text(ui.home_tri, s.home_tri);

    if (show_he) {
        snprintf(sub_buf, sizeof(sub_buf), "%dH  %dE", s.home_hits, s.home_errors);
        lv_label_set_text(ui.home_sub, sub_buf);
    } else {
        lv_label_set_text(ui.home_sub, s.home_record);
    }

    set_visible(ui.home_score_clip, show_scores);
    if (show_scores) {
        bool roll = animate && (s_prev_state == STATE_LIVE || s_prev_state == STATE_BETWEEN);
        ui_roll_score(true, s.home_runs, roll);
    }

    set_visible(ui.left_footer, s.state == STATE_PREGAME && s.series_footer[0] != '\0');
    if (s.state == STATE_PREGAME) {
        lv_label_set_text(ui.left_footer, s.series_footer);
    }
}

void ui_tick_countdowns(const ScorebugSnapshot& s) {
    time_t now = time(nullptr);
    if (now < 1735689600L) now = 1795838400L;

    if (s.state == STATE_PREGAME) {
        if (s.is_postponed) {
            lv_label_set_text(ui.pre_countdown, "POSTPONED");
        } else if (s.is_delayed) {
            lv_label_set_text(ui.pre_countdown, "DELAYED");
        } else if (s.is_warmup) {
            lv_label_set_text(ui.pre_countdown, "WARMUP");
        } else if (s.first_pitch_utc > now) {
            long diff = (long)(s.first_pitch_utc - now);
            long hrs = diff / 3600;
            long mins = (diff % 3600) / 60;
            char cb[32];
            if (hrs > 0) snprintf(cb, sizeof(cb), "IN %ldH %02ldM", hrs, mins);
            else if (mins > 0) snprintf(cb, sizeof(cb), "IN %ldM", mins);
            else strlcpy(cb, "STARTING SOON", sizeof(cb));
            lv_label_set_text(ui.pre_countdown, cb);
        } else {
            lv_label_set_text(ui.pre_countdown, "FIRST PITCH");
        }

        if (s.is_spring_training && s.opening_day_utc > now) {
            long od_diff = (long)(s.opening_day_utc - now);
            long d = od_diff / 86400;
            long h = (od_diff % 86400) / 3600;
            char buf[24];
            snprintf(buf, sizeof(buf), "%ldD %02ldH", d, h);
            lv_label_set_text(ui.pre_st_od_val, buf);
        }
    } else if (s.state == STATE_ST_OFFDAY) {
        long diff = (s.opening_day_utc > now) ? (long)(s.opening_day_utc - now) : 0;
        long d = diff / 86400;
        long h = (diff % 86400) / 3600;
        long m = (diff % 3600) / 60;
        char b1[8], b2[8], b3[8];
        snprintf(b1, sizeof(b1), "%02ld", d > 99 ? 99 : d);
        snprintf(b2, sizeof(b2), "%02ld", h);
        snprintf(b3, sizeof(b3), "%02ld", m);
        lv_label_set_text(ui.sto_dd, b1);
        lv_label_set_text(ui.sto_hh, b2);
        lv_label_set_text(ui.sto_mm, b3);
    } else if (s.state == STATE_OFFSEASON) {
        time_t target = (s.next_st_utc > now) ? s.next_st_utc : s.opening_day_utc;
        long diff = (target > now) ? (long)(target - now) : 0;
        long d = diff / 86400;
        long h = (diff % 86400) / 3600;
        long m = (diff % 3600) / 60;

        // Automatically switch from Swiss Desk Clock -> Spring Training Countdown at <= 30 days out!
        bool show_clock = s.offseason_clock_enabled && (d > 30);
        set_visible(ui.os_clock_grp,     show_clock);
        set_visible(ui.os_countdown_grp, !show_clock);

        if (show_clock) {
            static const char* kDays[7]   = {"SUNDAY","MONDAY","TUESDAY","WEDNESDAY","THURSDAY","FRIDAY","SATURDAY"};
            static const char* kMonths[12] = {"JAN","FEB","MAR","APR","MAY","JUN","JUL","AUG","SEP","OCT","NOV","DEC"};
            struct tm lt = {};
            localtime_r(&now, &lt);

            char dbuf[36];
            snprintf(dbuf, sizeof(dbuf), "%s · %s %d", kDays[lt.tm_wday % 7], kMonths[lt.tm_mon % 12], lt.tm_mday);
            lv_label_set_text(ui.os_clk_date, dbuf);

            int hr12 = lt.tm_hour % 12;
            if (hr12 == 0) hr12 = 12;
            char tbuf[12];
            snprintf(tbuf, sizeof(tbuf), "%d:%02d", hr12, lt.tm_min);
            lv_label_set_text(ui.os_clk_time, tbuf);
            lv_label_set_text(ui.os_clk_ampm, (lt.tm_hour >= 12) ? "PM" : "AM");
            lv_obj_align(ui.os_clk_time, LV_ALIGN_TOP_MID, -22, 100);
            lv_obj_align_to(ui.os_clk_ampm, ui.os_clk_time, LV_ALIGN_OUT_RIGHT_BOTTOM, 14, -14);

            char sbuf[48];
            bool to_st = (s.next_st_utc > now);
            snprintf(sbuf, sizeof(sbuf), "%s IN %ld DAYS",
                     to_st ? "SPRING TRAINING" : "OPENING DAY", d);
            lv_label_set_text(ui.os_clk_st_days, sbuf);
        } else {
            char b1[8], b2[8], b3[8];
            if (d >= 100) snprintf(b1, sizeof(b1), "%ld", d > 999 ? 999 : d);
            else          snprintf(b1, sizeof(b1), "%02ld", d);
            snprintf(b2, sizeof(b2), "%02ld", h);
            snprintf(b3, sizeof(b3), "%02ld", m);
            lv_label_set_text(ui.os_ddd, b1);
            lv_label_set_text(ui.os_hh, b2);
            lv_label_set_text(ui.os_mm, b3);
        }
    }
}

void ui_render_snapshot(const ScorebugSnapshot& s, bool animate) {
    const bool uses_left_anchor = (s.state == STATE_LIVE || s.state == STATE_BETWEEN ||
                                   s.state == STATE_PREGAME || s.state == STATE_POSTGAME);
    const ScreenState prev_st = s_prev_state;

    set_visible(ui.left_anchor,   uses_left_anchor);
    set_visible(ui.main_viewport, uses_left_anchor);
    set_visible(ui.st_live,       s.state == STATE_LIVE);
    set_visible(ui.st_between,    s.state == STATE_BETWEEN);
    set_visible(ui.st_pregame,    s.state == STATE_PREGAME);
    set_visible(ui.st_postgame,   s.state == STATE_POSTGAME);
    set_visible(ui.st_offday,     s.state == STATE_OFFDAY);
    set_visible(ui.st_st_offday,  s.state == STATE_ST_OFFDAY);
    set_visible(ui.st_offseason,  s.state == STATE_OFFSEASON);
    set_visible(ui.st_boot,       s.state == STATE_BOOT);
    set_visible(ui.st_portal,     s.state == STATE_CAPTIVE_PORTAL);
    set_visible(ui.st_setup_team, s.state == STATE_SETUP_TEAM);
    set_visible(ui.st_ota,        s.state == STATE_OTA_UPDATING);

    // Glanceable remote diagnostic badge (persistent >3m ERR-* or stale offline)
    if (s.error_code[0] != '\0' && s.state != STATE_OTA_UPDATING) {
        if (s.state == STATE_BOOT) {
            lv_label_set_text(ui.boot_err_label, s.error_code);
            set_visible(ui.boot_err_label, true);
            set_visible(ui.stale_badge, false);
        } else {
            set_visible(ui.boot_err_label, false);
            lv_label_set_text(ui.stale_badge, s.error_code);
            set_visible(ui.stale_badge, true);
        }
    } else if (s.stale_offline && s.state != STATE_CAPTIVE_PORTAL &&
               s.state != STATE_SETUP_TEAM && s.state != STATE_OTA_UPDATING &&
               s.state != STATE_BOOT) {
        set_visible(ui.boot_err_label, false);
        lv_label_set_text(ui.stale_badge, "OFFLINE · RECONNECTING");
        set_visible(ui.stale_badge, true);
    } else {
        set_visible(ui.boot_err_label, false);
        set_visible(ui.stale_badge, false);
    }

    if (uses_left_anchor) {
        update_left_anchor(s, animate);
    }

    switch (s.state) {
        case STATE_BOOT:
            lv_label_set_text(ui.boot_label, s.boot_status[0] ? s.boot_status : "INITIALIZING...");
            break;

        case STATE_LIVE: {
            char buf[32];
            if (s.is_delayed) {
                lv_obj_set_style_text_color(ui.live_inning, lv_color_hex(COL_BASE_ON), 0);
                lv_label_set_text(ui.live_inning, "DELAYED");
            } else {
                lv_obj_set_style_text_color(ui.live_inning, lv_color_hex(COL_TEXT), 0);
                snprintf(buf, sizeof(buf), "%s %s", s.is_top_inning ? "▲" : "▼", s.inning_ordinal);
                lv_label_set_text(ui.live_inning, buf);
            }
            redraw_bases_internal(s.on_first, s.on_second, s.on_third, s_base_flash_idx);

            for (int i = 0; i < 3; ++i) {
                bool lit = (i < s.outs);
                lv_obj_set_style_bg_color(ui.live_out_dots[i], lv_color_hex(lit ? COL_OUT_ON : COL_OUT_OFF), 0);
                if (animate && prev_st == STATE_LIVE && lit && s_prev_outs >= 0 && i >= s_prev_outs) {
                    lv_anim_delete(ui.live_out_dots[i], exec_out_dot_size);
                    lv_anim_t a;
                    lv_anim_init(&a);
                    lv_anim_set_var(&a, ui.live_out_dots[i]);
                    lv_anim_set_exec_cb(&a, exec_out_dot_size);
                    lv_anim_set_values(&a, 14, 18);
                    lv_anim_set_duration(&a, 110);
                    lv_anim_set_playback_duration(&a, 130);
                    lv_anim_set_path_cb(&a, lv_anim_path_overshoot);
                    lv_anim_start(&a);
                }
            }
            s_prev_outs = s.outs;

            snprintf(buf, sizeof(buf), "%d-%d", s.balls, s.strikes);
            lv_label_set_text(ui.live_count, buf);

            if (s.no_hitter_state > 0) {
                const char* ntri = mlb_team_tricode_by_id(s.no_hitter_team_id);
                snprintf(buf, sizeof(buf), "%s %s", ntri,
                         (s.no_hitter_state >= 2) ? "PERFECT GAME" : "NO-HITTER");
                lv_label_set_text(ui.live_nh_lbl, buf);
                set_visible(ui.live_nh_pill, true);
            } else {
                set_visible(ui.live_nh_pill, false);
            }

            lv_label_set_text(ui.live_p_name, s.pitcher_name);
            snprintf(buf, sizeof(buf), "%dP", s.pitcher_pitches);
            lv_label_set_text(ui.live_p_count, buf);
            lv_label_set_text(ui.live_p_sub, s.pitcher_sub);

            lv_label_set_text(ui.live_b_name, s.batter_name);
            lv_label_set_text(ui.live_b_today, s.batter_today);
            lv_label_set_text(ui.live_b_sub, s.batter_sub);

            char pitch_sig[48];
            if (s.has_statcast_pitch && s.speed_mph > 1.0f) {
                set_visible(ui.live_speed, true);
                set_visible(ui.live_unit, true);
                set_visible(ui.live_pitch_type, true);
                set_visible(ui.live_fallback, false);

                snprintf(buf, sizeof(buf), "%.1f", s.speed_mph);
                lv_label_set_text(ui.live_speed, buf);
                lv_label_set_text(ui.live_unit, s.is_ball_in_play ? "EV" : "MPH");
                lv_obj_set_x(ui.live_unit, (s.speed_mph >= 100.0f) ? 114 : 96);
                lv_obj_set_style_text_color(ui.live_pitch_type, lv_color_hex(s.pitch_color ? s.pitch_color : COL_TEXT), 0);
                lv_label_set_text(ui.live_pitch_type, s.pitch_type);
                snprintf(pitch_sig, sizeof(pitch_sig), "%.1f|%s|%d", s.speed_mph, s.pitch_type, s.play_index);
            } else {
                set_visible(ui.live_speed, false);
                set_visible(ui.live_unit, false);
                set_visible(ui.live_pitch_type, false);
                set_visible(ui.live_fallback, true);
                lv_label_set_text(ui.live_fallback, s.fallback_play_text[0] ? s.fallback_play_text : "IN PROGRESS");
                snprintf(pitch_sig, sizeof(pitch_sig), "FB|%s", s.fallback_play_text);
            }

            // Ambient 250ms right-to-left pitch telemetry slide on pitch update
            if (animate && prev_st == STATE_LIVE && s_prev_pitch_sig[0] && strcmp(pitch_sig, s_prev_pitch_sig) != 0) {
                lv_anim_delete(ui.live_strip_inner, exec_set_x);
                lv_anim_t a;
                lv_anim_init(&a);
                lv_anim_set_var(&a, ui.live_strip_inner);
                lv_anim_set_exec_cb(&a, exec_set_x);
                lv_anim_set_values(&a, 299, 0);
                lv_anim_set_duration(&a, 250);
                lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
                lv_anim_start(&a);
            }
            strlcpy(s_prev_pitch_sig, pitch_sig, sizeof(s_prev_pitch_sig));

            // Smooth horizontal wipe when returning from Between Innings
            if (animate && prev_st == STATE_BETWEEN) {
                slide_in_panel(ui.st_live);
            } else {
                lv_obj_set_x(ui.st_live, 0);
            }
            break;
        }

        case STATE_BETWEEN: {
            char buf[32];
            bool is_mid = (strcasecmp(s.inning_state, "Middle") == 0);
            snprintf(buf, sizeof(buf), "%s %s", is_mid ? "MID" : "END", s.inning_ordinal);
            lv_label_set_text(ui.btw_inning, buf);

            snprintf(buf, sizeof(buf), "DUE UP · %s", s.due_up_team);
            lv_label_set_text(ui.btw_due_hdr, buf);
            for (int i = 0; i < 3; ++i) {
                snprintf(buf, sizeof(buf), "#%u", s.due_up[i].slot);
                lv_label_set_text(ui.btw_due_slot[i], buf);
                lv_label_set_text(ui.btw_due_name[i], s.due_up[i].name);
                lv_label_set_text(ui.btw_due_line[i], s.due_up[i].line);
                lv_label_set_text(ui.btw_due_season[i], s.due_up[i].season);
            }
            lv_obj_set_style_bg_color(ui.btw_p_bar,
                                      lv_color_hex(s.btw_pitcher_accent ? s.btw_pitcher_accent : COL_TEXT), 0);
            lv_label_set_text(ui.btw_p_name, s.btw_pitcher_name[0] ? s.btw_pitcher_name : "TBD");
            lv_label_set_text(ui.btw_p_stats, s.btw_pitcher_stats);
            if (s.no_hitter_state > 0) {
                const char* ntri = mlb_team_tricode_by_id(s.no_hitter_team_id);
                snprintf(buf, sizeof(buf), "%s %s", ntri,
                         (s.no_hitter_state >= 2) ? "PERFECT GAME" : "NO-HITTER");
                lv_label_set_text(ui.btw_nh_lbl, buf);
                set_visible(ui.btw_nh_lbl, true);
            } else {
                set_visible(ui.btw_nh_lbl, false);
            }

            if (animate && prev_st == STATE_LIVE) {
                slide_in_panel(ui.st_between);
            } else {
                lv_obj_set_x(ui.st_between, 0);
            }
            break;
        }

        case STATE_PREGAME: {
            lv_label_set_text(ui.pre_kicker,
                              s.is_postponed ? "GAME STATUS" :
                              (s.is_delayed ? "DELAYED" : "FIRST PITCH"));
            if (s.first_pitch_utc > 0) {
                struct tm lt = {};
                localtime_r(&s.first_pitch_utc, &lt);
                int hr = lt.tm_hour % 12; if (hr == 0) hr = 12;
                char tb[16];
                snprintf(tb, sizeof(tb), "%d:%02d %s", hr, lt.tm_min, (lt.tm_hour >= 12) ? "PM" : "AM");
                lv_label_set_text(ui.pre_time, tb);
            } else {
                lv_label_set_text(ui.pre_time, "TBD");
            }

            // 3 dedicated centered lines: Stadium / Temp+Condition / TV Channel
            lv_label_set_text(ui.pre_venue_lbl, s.pre_venue);
            bool has_weather = (s.pre_weather[0] != '\0');
            set_visible(ui.pre_weather_lbl, has_weather);
            if (has_weather) {
                lv_label_set_text(ui.pre_weather_lbl, s.pre_weather);
            }
            bool has_tv = (s.pre_tv[0] != '\0');
            set_visible(ui.pre_tv_lbl, has_tv);
            if (has_tv) {
                lv_label_set_text(ui.pre_tv_lbl, s.pre_tv);
                lv_obj_set_y(ui.pre_tv_lbl, has_weather ? 256 : 220);
            }

            lv_label_set_text(ui.pre_away_tri, s.away_tri);
            lv_label_set_text(ui.pre_away_p, s.away_prob_name[0] ? s.away_prob_name : "TBD");
            lv_label_set_text(ui.pre_away_p_sub, s.away_prob_stats);

            lv_label_set_text(ui.pre_home_tri, s.home_tri);
            lv_label_set_text(ui.pre_home_p, s.home_prob_name[0] ? s.home_prob_name : "TBD");
            lv_label_set_text(ui.pre_home_p_sub, s.home_prob_stats);

            // Header ALWAYS locked to y=27 (cap-top y=32, matching FIRST PITCH!).
            // Regular Season shares the exact y=160 mid-screen hairline with Col 2!
            bool show_st_strip = (s.is_spring_training && s.opening_day_utc > 0);
            set_visible(ui.pre_st_strip, show_st_strip);
            lv_obj_set_y(ui.pre_prob_hdr, 27);
            if (show_st_strip) {
                lv_obj_set_y(ui.pre_away_tri,   69);
                lv_obj_set_y(ui.pre_away_p,     58);
                lv_obj_set_y(ui.pre_away_p_sub, 96);
                lv_obj_set_y(ui.pre_prob_div,   132);
                lv_obj_set_y(ui.pre_home_tri,   155);
                lv_obj_set_y(ui.pre_home_p,     144);
                lv_obj_set_y(ui.pre_home_p_sub, 182);
            } else {
                lv_obj_set_y(ui.pre_away_tri,   77);
                lv_obj_set_y(ui.pre_away_p,     66);
                lv_obj_set_y(ui.pre_away_p_sub, 112);
                lv_obj_set_y(ui.pre_prob_div,   160);
                lv_obj_set_y(ui.pre_home_tri,   197);
                lv_obj_set_y(ui.pre_home_p,     186);
                lv_obj_set_y(ui.pre_home_p_sub, 232);
            }

            ui_tick_countdowns(s);
            break;
        }

        case STATE_POSTGAME: {
            char buf[24];
            if (s.inning > 9 && s.inning != s.scheduled_innings) {
                snprintf(buf, sizeof(buf), "FINAL / %d", s.inning);
                lv_label_set_text(ui.post_final, buf);
            } else {
                lv_label_set_text(ui.post_final, "FINAL");
            }
            lv_obj_set_style_text_color(ui.post_summary,
                                        lv_color_hex(s.is_spring_training ? COL_BASE_ON : COL_MUTED), 0);
            lv_label_set_text(ui.post_summary, s.tracked_summary);

            set_visible(ui.post_dec_w_grp, s.win_pitcher[0] != '\0');
            lv_label_set_text(ui.post_dec_w_val, s.win_pitcher);

            set_visible(ui.post_dec_l_grp, s.loss_pitcher[0] != '\0');
            lv_label_set_text(ui.post_dec_l_val, s.loss_pitcher);

            set_visible(ui.post_dec_sv_grp, s.save_pitcher[0] != '\0');
            lv_label_set_text(ui.post_dec_sv_val, s.save_pitcher);

            for (int i = 0; i < 2; ++i) {
                lv_label_set_text(ui.post_perf_name[i], s.performers[i].name);
                lv_label_set_text(ui.post_perf_line[i], s.performers[i].stat_line);
                lv_label_set_text(ui.post_perf_sub[i], s.performers[i].sub_line);
            }
            lv_obj_set_x(ui.st_postgame, 0);
            break;
        }

        case STATE_OFFDAY: {
            const MlbTeamInfo* tr = mlb_team_by_id(s.tracked_team_id);
            lv_obj_set_style_bg_color(ui.off_bar, lv_color_hex(tr->theme.accent_primary), 0);
            lv_label_set_text(ui.off_tri, tr->tricode);
            lv_label_set_text(ui.off_rec, s.tracked_record_streak);
            lv_label_set_text(ui.off_next_opp, s.next_game_matchup);
            lv_label_set_text(ui.off_next_dt, s.next_game_datetime);
            lv_label_set_text(ui.off_next_det, s.next_game_detail);
            lv_label_set_text(ui.off_div_hdr, s.division_name);

            for (int i = 0; i < 5; ++i) {
                bool valid = (i < s.standings_count);
                set_visible(ui.off_row_tri[i], valid);
                set_visible(ui.off_row_wl[i], valid);
                set_visible(ui.off_row_gb[i], valid);
                set_visible(ui.off_row_l10[i], valid);
                set_visible(ui.off_row_strk[i], valid);
                if (!valid) {
                    set_visible(ui.off_row_tick[i], false);
                    continue;
                }
                const StandingRow& row = s.standings[i];
                bool is_tracked = (row.team_id == s.tracked_team_id);
                set_visible(ui.off_row_tick[i], is_tracked);
                if (is_tracked) {
                    lv_obj_set_style_bg_color(ui.off_row_tick[i], lv_color_hex(tr->theme.accent_primary), 0);
                }
                uint32_t col = is_tracked ? COL_TEXT : COL_DIM;
                lv_obj_set_style_text_font(ui.off_row_tri[i], is_tracked ? &inter_bold_24 : &inter_semibold_22, 0);
                lv_obj_set_style_text_font(ui.off_row_wl[i],  is_tracked ? &inter_semibold_22 : &inter_medium_20, 0);
                lv_obj_set_style_text_color(ui.off_row_tri[i],  lv_color_hex(col), 0);
                lv_obj_set_style_text_color(ui.off_row_wl[i],   lv_color_hex(col), 0);
                lv_obj_set_style_text_color(ui.off_row_gb[i],   lv_color_hex(col), 0);
                lv_obj_set_style_text_color(ui.off_row_l10[i],  lv_color_hex(col), 0);
                lv_obj_set_style_text_color(ui.off_row_strk[i], lv_color_hex(col), 0);

                lv_label_set_text(ui.off_row_tri[i], row.tricode);
                lv_label_set_text(ui.off_row_wl[i],  row.wl);
                lv_label_set_text(ui.off_row_gb[i],  row.gb);
                lv_label_set_text(ui.off_row_l10[i], row.l10);
                lv_label_set_text(ui.off_row_strk[i], row.strk);
            }
            break;
        }

        case STATE_ST_OFFDAY: {
            const MlbTeamInfo* tr = mlb_team_by_id(s.tracked_team_id);
            lv_obj_set_style_bg_color(ui.sto_bar, lv_color_hex(tr->theme.accent_primary), 0);
            lv_label_set_text(ui.sto_tri, tr->tricode);
            lv_label_set_text(ui.sto_next_opp, s.next_game_matchup);
            lv_label_set_text(ui.sto_next_dt, s.next_game_datetime);
            lv_label_set_text(ui.sto_next_venue, s.next_game_detail);

            char footer[96];
            if (s.opening_day_matchup[0] && s.opening_day_date_str[0]) {
                snprintf(footer, sizeof(footer), "%s · %s · %s",
                         s.opening_day_matchup, s.opening_day_date_str, s.opening_day_venue);
            } else {
                strlcpy(footer, "OPENING DAY SCHEDULE PENDING", sizeof(footer));
            }
            lv_label_set_text(ui.sto_od_footer, footer);
            ui_tick_countdowns(s);
            break;
        }

        case STATE_OFFSEASON: {
            const MlbTeamInfo* tr = mlb_team_by_id(s.tracked_team_id);
            time_t now = time(nullptr);
            bool counting_to_st = (s.next_st_utc > now);
            lv_obj_set_style_bg_color(ui.os_bar, lv_color_hex(tr->theme.accent_primary), 0);
            lv_label_set_text(ui.os_sublabel,
                              counting_to_st ? "COUNTDOWN TO SPRING TRAINING"
                                             : "COUNTDOWN TO OPENING DAY");
            if (counting_to_st && s.next_st_matchup[0]) {
                lv_label_set_text(ui.os_matchup, s.next_st_matchup);
                lv_label_set_text(ui.os_date_venue, s.next_st_date_venue);
                char sub[112];
                snprintf(sub, sizeof(sub), "%s · %s", s.next_st_matchup, s.next_st_date_venue);
                lv_label_set_text(ui.os_clk_st_sub, sub);
            } else if (s.opening_day_matchup[0]) {
                lv_label_set_text(ui.os_matchup, s.opening_day_matchup);
                char dv[64];
                snprintf(dv, sizeof(dv), "%s · %s", s.opening_day_date_str, s.opening_day_venue);
                lv_label_set_text(ui.os_date_venue, dv);
                char sub[112];
                snprintf(sub, sizeof(sub), "%s · %s", s.opening_day_matchup, dv);
                lv_label_set_text(ui.os_clk_st_sub, sub);
            } else {
                lv_label_set_text(ui.os_matchup, "SCHEDULE PENDING");
                lv_label_set_text(ui.os_date_venue, "MLB STATS API");
                lv_label_set_text(ui.os_clk_st_sub, "MLB STATS API");
            }
            ui_tick_countdowns(s);
            break;
        }

        case STATE_OTA_UPDATING: {
            char buf[64];
            snprintf(buf, sizeof(buf), "UPDATING FIRMWARE · %u%%", s.ota_percent);
            lv_label_set_text(ui.ota_title, buf);
            lv_bar_set_value(ui.ota_bar, s.ota_percent, LV_ANIM_OFF);
            lv_label_set_text(ui.ota_sub, s.ota_status[0] ? s.ota_status : "DO NOT UNPLUG POWER");
            break;
        }

        case STATE_SETUP_TEAM: {
            static char s_last_setup_qr[64] = "";
            const char* ip = s.setup_ip[0] ? s.setup_ip : "0.0.0.0";
            const char* dn = s.setup_mdns[0] ? s.setup_mdns : "scorebug";
            char ip_url[64];
            char mdns_url[76];
            snprintf(ip_url, sizeof(ip_url), "http://%s/setup", ip);
            snprintf(mdns_url, sizeof(mdns_url), "http://%s.local/setup", dn);
            lv_label_set_text(ui.setup_ip_url, ip_url);
            lv_label_set_text(ui.setup_mdns_url, mdns_url);
            if (strcmp(s_last_setup_qr, ip_url) != 0) {
                strlcpy(s_last_setup_qr, ip_url, sizeof(s_last_setup_qr));
                lv_qrcode_update(ui.setup_qr, ip_url, strlen(ip_url));
            }
            break;
        }

        case STATE_CAPTIVE_PORTAL:
        default:
            break;
    }

    s_prev_state = s.state;
}

void ui_show_ota_progress(uint8_t percent, const char* status_text) {
    if (!display_lock(500)) return;
    ScorebugSnapshot ota_snap = {};
    ota_snap.state = STATE_OTA_UPDATING;
    ota_snap.ota_percent = percent;
    strlcpy(ota_snap.ota_status, status_text ? status_text : "", sizeof(ota_snap.ota_status));
    ui_render_snapshot(ota_snap, false);
    display_unlock();
}

lv_obj_t* ui_get_overlay_layer() {
    return ui.overlay_layer;
}

bool ui_is_device_info_visible() {
    return s_info_visible;
}

void ui_toggle_device_info_overlay(const char* device_name, const char* ip_str,
                                   const char* fw_version, int rssi,
                                   uint8_t stream_delay_sec, bool postseason_follow,
                                   uint32_t team_accent, uint32_t duration_ms) {
    (void)stream_delay_sec;
    (void)postseason_follow;
    if (!ui.info_card) return;

    if (s_info_timer) {
        lv_timer_delete(s_info_timer);
        s_info_timer = nullptr;
    }

    if (s_info_visible) {
        info_dismiss_timer_cb(nullptr);
        return;
    }

    const char* dn = (device_name && device_name[0]) ? device_name : "yankees-scorebug";
    const char* ip = (ip_str && ip_str[0]) ? ip_str : "192.168.4.1";
    const char* fw = (fw_version && fw_version[0]) ? fw_version : "1.0.0";

    lv_obj_set_style_bg_color(ui.info_bar, lv_color_hex(team_accent ? team_accent : COL_TEXT), 0);

    char url_disp[72];
    snprintf(url_disp, sizeof(url_disp), "%s.local", dn);
    lv_label_set_text(ui.info_url, url_disp);

    char meta[72];
    if (rssi != 0) {
        snprintf(meta, sizeof(meta), "%s · v%s · %d dBm", ip, fw, rssi);
    } else {
        snprintf(meta, sizeof(meta), "%s · v%s", ip, fw);
    }
    lv_label_set_text(ui.info_meta, meta);

    char qr_url[64];
    snprintf(qr_url, sizeof(qr_url), "http://%s/", ip);
    lv_qrcode_update(ui.info_qr, qr_url, strlen(qr_url));

    lv_obj_set_pos(ui.info_card, 0, 0);
    lv_obj_set_width(ui.info_card, 0);
    lv_obj_set_hidden(ui.info_card, false);
    lv_obj_move_foreground(ui.info_card);
    lv_anim_delete(ui.info_card, exec_set_w);

    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, ui.info_card);
    lv_anim_set_exec_cb(&a, exec_set_w);
    lv_anim_set_values(&a, 0, UI_WIDTH);
    lv_anim_set_duration(&a, 240);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);

    s_info_visible = true;
    s_info_timer = lv_timer_create(info_dismiss_timer_cb, duration_ms, nullptr);
    lv_timer_set_repeat_count(s_info_timer, 1);
}
