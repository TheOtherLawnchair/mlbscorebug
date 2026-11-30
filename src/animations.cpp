#include "animations.h"
#include "board_config.h"
#include "mlb_teams.h"
#include "fonts/fonts.h"
#include "display/display_driver.h"
#include "ui/scorebug_ui.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"

// Strict flat vector color tokens
static constexpr uint32_t COL_BG       = 0x000000;
static constexpr uint32_t COL_STRIP    = 0x141416;
static constexpr uint32_t COL_DIV      = 0x1F1F23;
static constexpr uint32_t COL_TEXT     = 0xFFFFFF;
static constexpr uint32_t COL_MUTED    = 0x71717A;
static constexpr uint32_t COL_SUB_LT   = 0xA1A1AA;
static constexpr uint32_t COL_AMBER    = 0xF59E0B;
static constexpr uint32_t COL_CORAL    = 0xEF4444;

// Match Live Inning right zone (x=489..820) and telemetry strip (x=505, y=212, w=299, h=72)
static constexpr int32_t kT2X = 489;
static constexpr int32_t kT2W = UI_WIDTH - kT2X;
static constexpr int32_t kT3X = 505;
static constexpr int32_t kT3Y = 212;
static constexpr int32_t kT3W = 299;
static constexpr int32_t kT3H = 72;

// ---------- Persistent Pre-Allocated Overlay Widget Pool (Zero Runtime Heap Allocation) ----------
static struct {
    lv_obj_t* root; // ui_get_overlay_layer()

    // --- Tier 1: Full-Screen Kinetic Shutter (820x320) ---
    lv_obj_t* t1_shutter;      // Expands width 0/4 -> 820, exits by sliding x: 0 -> 820
    lv_obj_t* t1_inner;        // Fixed 820x320 layout child inside shutter (clipped cleanly as shutter wipes!)
    lv_obj_t* t1_kicker;       // Micro-label ("SOLO", "2-RUN", "3-RUN")
    lv_obj_t* t1_headline;     // Giant 64px bold ("WALK-OFF", "GRAND SLAM", "HOME RUN", "YANKEES WIN", "TRIPLE PLAY")
    lv_obj_t* t1_badge;        // Oversized 84px "+4" badge (Grand Slam)
    lv_obj_t* t1_player;       // 46px bold batter last name or final score
    lv_obj_t* t1_divider;      // Crisp 1px horizontal divider
    lv_obj_t* t1_sub_left;     // Secondary line / batter + play description
    lv_obj_t* t1_sub_right;    // Statcast telemetry / score pill
    lv_obj_t* t1_score_bar;    // Flat inverted score pill/bar for Walk-Off / Game Win
    lv_obj_t* t1_score_txt;
    lv_obj_t* t1_progress;     // Subtle 3px bottom edge progress bar (y=317)

    // --- Tier 2: Right-Zone Contextual Clip Container (x=509, y=0, w=311, h=320) ---
    lv_obj_t* t2_clip;
    lv_obj_t* t2_card;         // Slides horizontally (311->0) or vertically (320->0) inside t2_clip
    lv_obj_t* t2_bar;          // 4px left accent bar (or sweeping speed bar)
    lv_obj_t* t2_wipe_flash;   // Fast kinetic accent wipe bar for DP / SB
    lv_obj_t* t2_kicker;       // Micro-label ("NOW PITCHING", "BOS HOME RUN", ...)
    lv_obj_t* t2_big_num;      // Giant "+1", "+2", "+3" (84px)
    lv_obj_t* t2_headline;     // 34px or 46px headline ("DOUBLE PLAY", "STOLEN BASE", "DOUBLE", "CAUGHT STEALING")
    lv_obj_t* t2_player;       // 24px bold player name
    lv_obj_t* t2_stat;         // 18px telemetry / pitch speed / out description
    lv_obj_t* t2_sub;          // 16px secondary line
    lv_obj_t* t2_k_total;      // 34px right-aligned pitcher K total ("9 K", "10 K")

    // Geometric vector K / backwards ꓘ (drawn via 3 crisp flat-capped lv_line strokes!)
    lv_obj_t* t2_k_box;
    lv_obj_t* t2_k_lines[3];

    // --- Tier 3: Bottom Telemetry Strip Clip Container (x=531, y=232, w=269, h=58) ---
    lv_obj_t* t3_clip;
    lv_obj_t* t3_banner;       // Flat #141416 bar sliding x: 269 -> 0
    lv_obj_t* t3_bar;          // 4px accent bar on left edge
    lv_obj_t* t3_label;        // Status text ("BOS SCORES · RBI SINGLE", "UNDER REVIEW", "OVERTURNED")
} am;

// Exact geometric vertex tables for bold Swiss 'K' and mirrored backwards 'ꓘ' inside 116x124 box
static const lv_point_precise_t kPtsForward[3][2] = {
    { {22,  8}, {22, 116} }, // Vertical stem
    { {94, 12}, {26,  66} }, // Upper arm
    { {44, 52}, {96, 114} }, // Lower leg
};
static const lv_point_precise_t kPtsBackward[3][2] = {
    { {94,  8}, {94, 116} }, // Mirrored vertical stem
    { {22, 12}, {90,  66} }, // Mirrored upper arm
    { {72, 52}, {20, 114} }, // Mirrored lower leg
};

// Runtime AnimationManager state
static bool s_enabled = true;
static bool s_running = false;
static bool s_fullscreen = false;
static bool s_active_fast_demo = false;
static ScorebugEvent s_active_evt = {};
static AnimDoneCallback s_done_cb = nullptr;
static AnimBeforeExitCallback s_before_exit_cb = nullptr;
static lv_timer_t* s_phase_timer = nullptr;
static lv_timer_t* s_exit_start_timer = nullptr;
static lv_timer_t* s_exit_timer = nullptr;

// Deferred exit animation parameters (scheduled via s_exit_start_timer so LVGL's
// per-(var, exec_cb) deduplication NEVER cancels the entry slide!)
enum ExitKind : uint8_t {
    EXIT_NONE = 0,
    EXIT_T1_SHUTTER_W,
    EXIT_T2_SLIDE_X,
    EXIT_T2_SLIDE_Y,
    EXIT_T3_SLIDE_X
};
static ExitKind s_pending_exit_kind = EXIT_NONE;
static uint32_t s_pending_exit_dur = 300;

// Demo Reel state
static bool s_demo_active = false;
static uint8_t s_demo_step = 0;
static uint32_t s_demo_next_ms = 0;

struct DemoEntry {
    ScorebugEventType type;
    int variant;
};
static const DemoEntry kDemoReel[] = {
    {EVT_TEAM_HR,          1}, // Solo HR
    {EVT_TEAM_HR,          2}, // 2-Run HR
    {EVT_TEAM_HR,          3}, // 3-Run HR
    {EVT_TEAM_GRAND_SLAM,  0},
    {EVT_TEAM_RUN,         1}, // Full-Screen Run Scored
    {EVT_TEAM_WALK_OFF,    0},
    {EVT_GAME_WIN,         0},
    {EVT_TEAM_TRIPLE_PLAY, 0},
    {EVT_TEAM_K,           0}, // Swinging K
    {EVT_TEAM_K_LOOKING,   0}, // Looking Backwards ꓘ
    {EVT_TEAM_DP,          0},
    {EVT_TEAM_SB,          0},
    {EVT_TEAM_CS_DEF,      0},
    {EVT_TEAM_XBH,         2}, // Double
    {EVT_TEAM_XBH,         3}, // Triple
    {EVT_PITCHING_CHANGE,  0},
    {EVT_OPP_HR,           0},
    {EVT_OPP_RUN,          0},
    {EVT_OPP_K,            0},
    {EVT_CHALLENGE_REVIEW, 0}, // Under Review -> Overturned
    {EVT_GAME_LOSS,        0},
};
static constexpr size_t kDemoCount = sizeof(kDemoReel) / sizeof(kDemoReel[0]);

// ---------- LVGL Primitive Helpers ----------
static void exec_x(void* o, int32_t v) { lv_obj_set_x((lv_obj_t*)o, v); }
static void exec_y(void* o, int32_t v) { lv_obj_set_y((lv_obj_t*)o, v); }
static void exec_w(void* o, int32_t v) { lv_obj_set_width((lv_obj_t*)o, v); }

// Delta-strip shutter wipe: resizes t1_shutter WITHOUT invalidating the already-painted
// interior [0..min(old_w, new_w)], invalidating ONLY the moving edge strip!
// Turns a 262,400px (820x320) full-screen redraw into a ~16,000px strip -> 40-60 FPS!
static void exec_t1_shutter_w(void* o, int32_t new_w) {
    lv_obj_t* obj = (lv_obj_t*)o;
    if (new_w < 0) new_w = 0;
    if (new_w > UI_WIDTH) new_w = UI_WIDTH;
    int32_t old_w = lv_obj_get_width(obj);
    if (new_w == old_w) return;

    lv_display_t* disp = lv_display_get_default();
    lv_display_enable_invalidation(disp, false);
    lv_obj_set_width(obj, new_w);
    lv_obj_update_layout(obj);
    lv_display_enable_invalidation(disp, true);

    lv_area_t dirty;
    dirty.x1 = (old_w < new_w) ? old_w : new_w;
    dirty.x2 = ((old_w > new_w) ? old_w : new_w) - 1;
    if (dirty.x1 > 0) dirty.x1 -= 1; // 1px overlap eliminates any seam
    if (dirty.x2 < dirty.x1) dirty.x2 = dirty.x1;
    if (dirty.x2 >= UI_WIDTH) dirty.x2 = UI_WIDTH - 1;
    dirty.y1 = 0;
    dirty.y2 = UI_HEIGHT - 1;
    lv_obj_invalidate_area(am.root, &dirty);
}

static lv_obj_t* mk_box(lv_obj_t* p, int32_t x, int32_t y, int32_t w, int32_t h,
                        uint32_t hex, lv_opa_t opa = LV_OPA_COVER) {
    lv_obj_t* o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(hex), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_clickable(o, false);
    return o;
}

static lv_obj_t* mk_lbl(lv_obj_t* p, const lv_font_t* font, uint32_t hex,
                        int32_t x, int32_t y, lv_text_align_t align = LV_TEXT_ALIGN_LEFT,
                        int32_t w = LV_SIZE_CONTENT) {
    lv_obj_t* l = lv_label_create(p);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(hex), 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_pos(l, x, y);
    if (w != LV_SIZE_CONTENT) {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    }
    lv_label_set_text(l, "");
    return l;
}

static void start_anim(lv_obj_t* obj, lv_anim_exec_xcb_t cb, int32_t start, int32_t end,
                       uint32_t dur_ms, uint32_t delay_ms = 0,
                       lv_anim_path_cb_t path = lv_anim_path_ease_out) {
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, cb);
    lv_anim_set_values(&a, start, end);
    lv_anim_set_duration(&a, dur_ms);
    lv_anim_set_delay(&a, delay_ms);
    lv_anim_set_path_cb(&a, path);
    lv_anim_start(&a);
}

static void stop_timers() {
    if (s_phase_timer)      { lv_timer_delete(s_phase_timer);      s_phase_timer      = nullptr; }
    if (s_exit_start_timer) { lv_timer_delete(s_exit_start_timer); s_exit_start_timer = nullptr; }
    if (s_exit_timer)       { lv_timer_delete(s_exit_timer);       s_exit_timer       = nullptr; }
    s_pending_exit_kind = EXIT_NONE;
}

static void finish_animation_cb(lv_timer_t* t) {
    (void)t;
    s_exit_timer = nullptr;
    ScorebugEventType done_type = s_active_evt.type;
    bool chain_win = s_active_evt.chain_game_win;
    AnimDoneCallback cb = s_done_cb;

    display_perf_log(event_type_name(done_type));
    anim_cancel_all();

    Serial.printf("[ANIM] Completed %s | heap=%uKB | psram=%uKB\n",
                  event_type_name(done_type),
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    if (s_demo_active) {
        s_demo_next_ms = millis() + 2000;
    }
    if (cb) {
        cb(done_type, chain_win);
    }
}

void anim_init(lv_obj_t* overlay_layer) {
    am.root = overlay_layer;
    // Keep transparent 820x320 root always visible so showing/hiding Tier 2 or Tier 3 children
    // NEVER triggers a full-screen 820x320 LVGL invalidation!
    lv_obj_set_hidden(am.root, false);

    // ===== Tier 1: Full-Screen Shutter Container =====
    am.t1_shutter   = mk_box(am.root, 0, 0, 0, UI_HEIGHT, 0xFFFFFF);
    am.t1_inner     = mk_box(am.t1_shutter, 0, 0, UI_WIDTH, UI_HEIGHT, 0xFFFFFF, LV_OPA_TRANSP);
    am.t1_kicker    = mk_lbl(am.t1_inner, &inter_semibold_22, 0x52525B, 48, 42, LV_TEXT_ALIGN_LEFT, 400);
    am.t1_headline  = mk_lbl(am.t1_inner, &inter_bold_64, 0x000000, 48, 76, LV_TEXT_ALIGN_LEFT, 724);
    am.t1_badge     = mk_lbl(am.t1_inner, &inter_bold_84, 0x000000, 620, 64, LV_TEXT_ALIGN_RIGHT, 152);
    am.t1_player    = mk_lbl(am.t1_inner, &inter_bold_46, 0x000000, 48, 156, LV_TEXT_ALIGN_LEFT, 724);
    am.t1_divider   = mk_box(am.t1_inner, 48, 224, 724, 1, 0x52525B);
    am.t1_sub_left  = mk_lbl(am.t1_inner, &inter_bold_24, 0x000000, 48, 242, LV_TEXT_ALIGN_LEFT, 420);
    am.t1_sub_right = mk_lbl(am.t1_inner, &inter_semibold_22, 0x52525B, 400, 244, LV_TEXT_ALIGN_RIGHT, 372);

    am.t1_score_bar = mk_box(am.t1_inner, 250, 214, 320, 56, 0x000000);
    am.t1_score_txt = mk_lbl(am.t1_score_bar, &inter_semibold_34, 0xFFFFFF, 0, 10, LV_TEXT_ALIGN_CENTER, 320);

    am.t1_progress  = mk_box(am.t1_inner, 0, UI_HEIGHT - 3, 0, 3, 0x000000);
    lv_obj_set_hidden(am.t1_shutter, true);

    // ===== Tier 2: Right-Zone Contextual Clip Container (x=489..820, w=331) =====
    am.t2_clip       = mk_box(am.root, kT2X, 0, kT2W, UI_HEIGHT, COL_BG, LV_OPA_TRANSP);
    am.t2_card       = mk_box(am.t2_clip, 0, 0, kT2W, UI_HEIGHT, COL_STRIP);
    am.t2_bar        = mk_box(am.t2_card, 0, 0, 4, UI_HEIGHT, 0xFFFFFF);
    am.t2_wipe_flash = mk_box(am.t2_card, 0, 0, 0, UI_HEIGHT, 0xFFFFFF);
    am.t2_kicker     = mk_lbl(am.t2_card, &inter_medium_16, COL_MUTED, 26, 30, LV_TEXT_ALIGN_LEFT, 285);
    am.t2_big_num    = mk_lbl(am.t2_card, &inter_bold_84, COL_TEXT, 24, 58, LV_TEXT_ALIGN_LEFT, 280);
    am.t2_headline   = mk_lbl(am.t2_card, &inter_semibold_34, COL_TEXT, 26, 74, LV_TEXT_ALIGN_LEFT, 285);
    am.t2_player     = mk_lbl(am.t2_card, &inter_bold_24, COL_TEXT, 26, 174, LV_TEXT_ALIGN_LEFT, 285);
    am.t2_stat       = mk_lbl(am.t2_card, &inter_semibold_18, COL_SUB_LT, 26, 218, LV_TEXT_ALIGN_LEFT, 285);
    am.t2_sub        = mk_lbl(am.t2_card, &inter_medium_16, COL_MUTED, 26, 254, LV_TEXT_ALIGN_LEFT, 285);
    am.t2_k_total    = mk_lbl(am.t2_card, &inter_semibold_34, COL_TEXT, 168, 150, LV_TEXT_ALIGN_RIGHT, 138);

    // Vector K / Backwards ꓘ box (top-left of right zone, 116x124)
    am.t2_k_box = mk_box(am.t2_card, 24, 30, 116, 124, COL_STRIP, LV_OPA_TRANSP);
    for (int i = 0; i < 3; ++i) {
        am.t2_k_lines[i] = lv_line_create(am.t2_k_box);
        lv_obj_set_style_line_width(am.t2_k_lines[i], 15, 0);
        lv_obj_set_style_line_color(am.t2_k_lines[i], lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_line_rounded(am.t2_k_lines[i], false, 0); // Flat Swiss terminals
        lv_line_set_points(am.t2_k_lines[i], kPtsForward[i], 2);
    }
    lv_obj_set_hidden(am.t2_k_box, true);
    lv_obj_set_hidden(am.t2_wipe_flash, true);
    lv_obj_set_hidden(am.t2_clip, true);

    // ===== Tier 3: Bottom Telemetry Strip Banner (x=505, y=212, w=299, h=72) =====
    am.t3_clip   = mk_box(am.root, kT3X, kT3Y, kT3W, kT3H, COL_BG, LV_OPA_TRANSP);
    am.t3_banner = mk_box(am.t3_clip, 0, 0, kT3W, kT3H, COL_STRIP);
    am.t3_bar    = mk_box(am.t3_banner, 0, 0, 4, kT3H, COL_MUTED);
    am.t3_label  = mk_lbl(am.t3_banner, &inter_medium_20, COL_SUB_LT, 18, 23, LV_TEXT_ALIGN_LEFT, kT3W - 28);
    lv_obj_set_hidden(am.t3_clip, true);
}

void anim_set_enabled(bool enabled) {
    s_enabled = enabled;
    if (!enabled) {
        s_demo_active = false;
        anim_cancel_all();
    }
}

bool anim_is_enabled() { return s_enabled; }
bool anim_is_running() { return s_running; }
bool anim_is_fullscreen() { return s_running && s_fullscreen; }
uint8_t anim_current_priority() { return s_running ? s_active_evt.priority : 0; }
ScorebugEventType anim_current_event() { return s_running ? s_active_evt.type : EVT_NONE; }

void anim_cancel_all() {
    stop_timers();
    s_running = false;
    s_fullscreen = false;
    s_done_cb = nullptr;
    s_before_exit_cb = nullptr;
    s_active_evt.type = EVT_NONE;
    s_active_evt.priority = 0;

    if (!am.root) return;

    lv_obj_t* targets[] = {
        am.t1_shutter, am.t1_inner, am.t1_kicker, am.t1_headline, am.t1_badge,
        am.t1_player, am.t1_sub_left, am.t1_sub_right, am.t1_score_bar, am.t1_progress,
        am.t2_card, am.t2_bar, am.t2_wipe_flash, am.t2_kicker, am.t2_big_num,
        am.t2_headline, am.t2_player, am.t2_stat, am.t2_sub, am.t2_k_total, am.t2_k_box,
        am.t3_banner, am.t3_label
    };
    for (lv_obj_t* o : targets) {
        if (o) lv_anim_delete(o, nullptr);
    }

    lv_obj_set_hidden(am.t1_shutter, true);
    lv_obj_set_hidden(am.t2_clip, true);
    lv_obj_set_hidden(am.t2_k_box, true);
    lv_obj_set_hidden(am.t2_wipe_flash, true);
    lv_obj_set_hidden(am.t3_clip, true);
}

// ---------- Tier 1 Helpers ----------
static void prepare_tier1(const TeamTheme& th) {
    // Resize to width=0 BEFORE unhiding so initial show invalidates 0 pixels!
    lv_obj_set_pos(am.t1_shutter, 0, 0);
    lv_obj_set_size(am.t1_shutter, 0, UI_HEIGHT);
    lv_obj_set_style_bg_color(am.t1_shutter, lv_color_hex(th.takeover_bg), 0);
    lv_obj_set_hidden(am.t1_shutter, false);

    lv_obj_set_pos(am.t1_inner, 0, 0);
    lv_obj_set_style_text_color(am.t1_kicker,    lv_color_hex(th.takeover_sub), 0);
    lv_obj_set_style_text_color(am.t1_headline,  lv_color_hex(th.takeover_fg),  0);
    lv_obj_set_style_text_color(am.t1_badge,     lv_color_hex(th.takeover_fg),  0);
    lv_obj_set_style_text_color(am.t1_player,    lv_color_hex(th.takeover_fg),  0);
    lv_obj_set_style_bg_color(am.t1_divider,     lv_color_hex(th.takeover_sub), 0);
    lv_obj_set_style_text_color(am.t1_sub_left,  lv_color_hex(th.takeover_fg),  0);
    lv_obj_set_style_text_color(am.t1_sub_right, lv_color_hex(th.takeover_sub), 0);
    lv_obj_set_style_bg_color(am.t1_score_bar,   lv_color_hex(th.takeover_fg),  0);
    lv_obj_set_style_text_color(am.t1_score_txt, lv_color_hex(th.takeover_bg),  0);
    lv_obj_set_style_bg_color(am.t1_progress,    lv_color_hex(th.takeover_fg),  0);

    lv_obj_set_hidden(am.t1_kicker, true);
    lv_obj_set_hidden(am.t1_badge, true);
    lv_obj_set_hidden(am.t1_player, true);
    lv_obj_set_hidden(am.t1_divider, true);
    lv_obj_set_hidden(am.t1_sub_left, true);
    lv_obj_set_hidden(am.t1_sub_right, true);
    lv_obj_set_hidden(am.t1_score_bar, true);
    lv_obj_set_hidden(am.t1_progress, true);
}

static void trigger_deferred_exit_cb(lv_timer_t* t) {
    (void)t;
    s_exit_start_timer = nullptr;
    ExitKind kind = s_pending_exit_kind;
    uint32_t dur = s_pending_exit_dur;
    s_pending_exit_kind = EXIT_NONE;

    // Allow caller to stage the next underlying screen (e.g., Between Innings after Triple Play,
    // Post-Game after Walk-Off / Win) invisibly behind the full-screen shutter before it retracts!
    if (s_before_exit_cb) {
        AnimBeforeExitCallback cb = s_before_exit_cb;
        s_before_exit_cb = nullptr;
        cb(s_active_evt.type);
    }

    switch (kind) {
        case EXIT_T1_SHUTTER_W:
            // Stop bottom progress bar before retracting shutter via delta strips (820 -> 0)
            lv_anim_delete(am.t1_progress, nullptr);
            start_anim(am.t1_shutter, exec_t1_shutter_w, UI_WIDTH, 0, dur, 0, lv_anim_path_ease_out);
            break;
        case EXIT_T2_SLIDE_X:
            start_anim(am.t2_card, exec_x, 0, kT2W, dur, 0, lv_anim_path_ease_out);
            break;
        case EXIT_T2_SLIDE_Y:
            start_anim(am.t2_card, exec_y, 0, UI_HEIGHT, dur, 0, lv_anim_path_ease_out);
            break;
        case EXIT_T3_SLIDE_X:
            start_anim(am.t3_banner, exec_x, 0, kT3W, dur, 0, lv_anim_path_ease_out);
            break;
        default:
            break;
    }

    s_exit_timer = lv_timer_create(finish_animation_cb, dur + 40, nullptr);
    lv_timer_set_repeat_count(s_exit_timer, 1);
}

static void schedule_deferred_exit(ExitKind kind, uint32_t hold_end_ms, uint32_t exit_dur_ms) {
    if (s_exit_start_timer) { lv_timer_delete(s_exit_start_timer); s_exit_start_timer = nullptr; }
    if (s_exit_timer)       { lv_timer_delete(s_exit_timer);       s_exit_timer       = nullptr; }
    s_pending_exit_kind = kind;
    s_pending_exit_dur = exit_dur_ms;
    s_exit_start_timer = lv_timer_create(trigger_deferred_exit_cb, hold_end_ms, nullptr);
    lv_timer_set_repeat_count(s_exit_start_timer, 1);
}

static void schedule_tier1_exit(uint32_t hold_end_ms, uint32_t exit_dur_ms = 320) {
    schedule_deferred_exit(EXIT_T1_SHUTTER_W, hold_end_ms, exit_dur_ms);
}

// ---------- Tier 2 Helpers ----------
static void prepare_tier2(uint32_t accent_hex, bool vertical_entry = false) {
    lv_obj_set_hidden(am.t2_clip, false);
    lv_obj_set_style_bg_color(am.t2_card, lv_color_hex(COL_STRIP), 0);
    lv_obj_set_style_bg_color(am.t2_bar, lv_color_hex(accent_hex), 0);
    lv_obj_set_pos(am.t2_bar, 0, 0);
    lv_obj_set_size(am.t2_bar, 4, UI_HEIGHT);
    lv_obj_set_pos(am.t2_card, vertical_entry ? 0 : kT2W, vertical_entry ? UI_HEIGHT : 0);

    lv_obj_set_hidden(am.t2_wipe_flash, true);
    lv_obj_set_hidden(am.t2_kicker, true);
    lv_obj_set_hidden(am.t2_big_num, true);
    lv_obj_set_hidden(am.t2_headline, true);
    lv_obj_set_hidden(am.t2_player, true);
    lv_obj_set_hidden(am.t2_stat, true);
    lv_obj_set_hidden(am.t2_sub, true);
    lv_obj_set_hidden(am.t2_k_total, true);
    lv_obj_set_hidden(am.t2_k_box, true);
}

static void schedule_tier2_exit(uint32_t total_ms, bool vertical_exit = false) {
    uint32_t exit_dur = 320;
    uint32_t hold_end_ms = (total_ms > exit_dur) ? (total_ms - exit_dur) : 240;
    schedule_deferred_exit(vertical_exit ? EXIT_T2_SLIDE_Y : EXIT_T2_SLIDE_X, hold_end_ms, exit_dur);
}

// ---------- Tier 3 Helpers ----------
static void show_tier3_banner(const char* text, uint32_t accent_hex, uint32_t text_hex,
                              uint32_t hold_ms, bool auto_exit = true) {
    lv_obj_set_hidden(am.t3_clip, false);
    lv_obj_set_style_bg_color(am.t3_bar, lv_color_hex(accent_hex), 0);
    lv_obj_set_style_text_color(am.t3_label, lv_color_hex(text_hex), 0);
    lv_label_set_text(am.t3_label, text);

    lv_obj_set_pos(am.t3_banner, kT3W, 0);
    start_anim(am.t3_banner, exec_x, kT3W, 0, 260, 0, lv_anim_path_ease_out);

    if (auto_exit) {
        schedule_deferred_exit(EXIT_T3_SLIDE_X, 260 + hold_ms, 260);
    }
}

// Challenge review second-phase callback (UNDER REVIEW -> OVERTURNED / CALL STANDS in demo/test mode)
static void review_phase2_cb(lv_timer_t* t) {
    (void)t;
    s_phase_timer = nullptr;
    const TeamTheme& th = mlb_team_theme_by_id(s_active_evt.tracked_team_id);
    bool overturned = true; // Demo shows crisp OVERTURNED in tracked team accent
    show_tier3_banner(overturned ? "OVERTURNED" : "CALL STANDS",
                      overturned ? th.accent_primary : COL_MUTED,
                      overturned ? th.accent_primary : COL_MUTED,
                      s_active_fast_demo ? 2500 : 5000, true);
}

// ---------- Main Animation Dispatcher ----------
void anim_trigger(const ScorebugEvent& evt, AnimDoneCallback on_done, bool fast_demo,
                  AnimBeforeExitCallback on_before_exit) {
    if (!am.root || evt.type == EVT_NONE) return;
    if (!s_enabled) {
        if (on_before_exit) on_before_exit(evt.type);
        if (on_done) on_done(evt.type, evt.chain_game_win);
        return;
    }

    // Cleanly cancel any in-flight animation before starting the new one
    anim_cancel_all();
    display_perf_reset();

    s_running = true;
    s_fullscreen = false;
    s_active_fast_demo = fast_demo;
    s_active_evt = evt;
    s_done_cb = on_done;
    s_before_exit_cb = on_before_exit;

    const TeamTheme& theme = mlb_team_theme_by_id(evt.tracked_team_id);
    const TeamTheme& actor_theme = mlb_team_theme_by_id(evt.actor_team_id ? evt.actor_team_id : evt.tracked_team_id);

    // Real-game durations vs. snappy Demo Reel preview pacing
    const uint32_t dur_t1_20s   = fast_demo ? 4800U : 20000U;  // HR, Grand Slam, Team Run, Triple Play
    const uint32_t dur_t1_final = fast_demo ? 5200U : 180000U; // Game Win & Walk-Off (3 minutes live!)

    Serial.printf("[ANIM] Start %s | team=%u (bg=#%06lX fg=#%06lX) | demo=%d | heap=%uKB psram=%uKB\n",
                  event_type_name(evt.type), evt.tracked_team_id,
                  (unsigned long)theme.takeover_bg, (unsigned long)theme.takeover_fg,
                  (int)fast_demo,
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    switch (evt.type) {
        // ==================== TIER 1: FULL-SCREEN KINETIC TAKEOVERS ====================
        case EVT_TEAM_WALK_OFF: {
            s_fullscreen = true;
            prepare_tier1(theme);
            lv_obj_set_style_text_align(am.t1_headline, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(am.t1_headline, 40, 84); // Start at slide-in origin (no mid-wipe jump!)
            lv_obj_set_width(am.t1_headline, 740);
            lv_label_set_text(am.t1_headline, "WALK-OFF");

            lv_obj_set_hidden(am.t1_sub_left, false);
            lv_obj_set_style_text_align(am.t1_sub_left, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_color(am.t1_sub_left, lv_color_hex(theme.takeover_sub), 0);
            lv_obj_set_pos(am.t1_sub_left, 40, 140);
            lv_obj_set_width(am.t1_sub_left, 740);
            lv_label_set_text(am.t1_sub_left, evt.secondary_line);

            lv_obj_set_hidden(am.t1_score_bar, false);
            lv_obj_set_pos(am.t1_score_bar, 240, 238); // Start at slide-in origin
            lv_obj_set_size(am.t1_score_bar, 340, 58);
            lv_label_set_text(am.t1_score_txt, evt.stat_line);

            lv_obj_set_hidden(am.t1_progress, false);
            lv_obj_set_size(am.t1_progress, 0, 3);

            // 320ms delta-strip shutter wipe 0 -> 820, 3-minute celebration hold (or 5.2s demo), then Post-Game
            const uint32_t hold_end = dur_t1_final - 320;
            start_anim(am.t1_shutter, exec_t1_shutter_w, 0, UI_WIDTH, 320, 0, lv_anim_path_ease_out);
            start_anim(am.t1_headline, exec_y, 84, 48, 280, 240, lv_anim_path_ease_out);
            start_anim(am.t1_score_bar, exec_y, 238, 206, 260, 300, lv_anim_path_overshoot);
            start_anim(am.t1_progress, exec_w, 0, UI_WIDTH, hold_end - 360, 340, lv_anim_path_linear);
            schedule_tier1_exit(hold_end, 320);
            break;
        }

        case EVT_TEAM_GRAND_SLAM: {
            s_fullscreen = true;
            prepare_tier1(theme);
            lv_obj_set_style_text_align(am.t1_headline, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_pos(am.t1_headline, 48, 44);
            lv_obj_set_width(am.t1_headline, 560);
            lv_label_set_text(am.t1_headline, "GRAND SLAM");

            lv_obj_set_hidden(am.t1_badge, false);
            lv_obj_set_pos(am.t1_badge, 616, 80); // Start at slide-in origin
            lv_label_set_text(am.t1_badge, "+4");

            lv_obj_set_hidden(am.t1_player, false);
            lv_obj_set_style_text_align(am.t1_player, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_pos(am.t1_player, 108, 134); // Start at slide-in origin
            lv_obj_set_width(am.t1_player, 724);
            lv_label_set_text(am.t1_player, evt.player_name);

            lv_obj_set_hidden(am.t1_divider, false);
            lv_obj_set_pos(am.t1_divider, 48, 214);

            lv_obj_set_hidden(am.t1_sub_left, false);
            lv_obj_set_style_text_align(am.t1_sub_left, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_style_text_color(am.t1_sub_left, lv_color_hex(theme.takeover_sub), 0);
            lv_obj_set_pos(am.t1_sub_left, 48, 238);
            lv_obj_set_width(am.t1_sub_left, 724);
            lv_label_set_text(am.t1_sub_left, evt.stat_line);

            lv_obj_set_hidden(am.t1_progress, false);
            lv_obj_set_size(am.t1_progress, 0, 3);
            const uint32_t hold_end = dur_t1_20s - 300;
            start_anim(am.t1_shutter, exec_t1_shutter_w, 0, UI_WIDTH, 300, 0, lv_anim_path_ease_out);
            start_anim(am.t1_badge, exec_y, 80, 38, 280, 240, lv_anim_path_overshoot);
            start_anim(am.t1_player, exec_x, 108, 48, 260, 260, lv_anim_path_ease_out);
            start_anim(am.t1_progress, exec_w, 0, UI_WIDTH, hold_end - 340, 320, lv_anim_path_linear);
            ui_pulse_team_bar(evt.tracked_is_home);
            ui_roll_score(evt.tracked_is_home, evt.tracked_is_home ? evt.home_runs : evt.away_runs, true);
            schedule_tier1_exit(hold_end, 300);
            break;
        }

        case EVT_TEAM_HR: {
            s_fullscreen = true;
            prepare_tier1(theme);
            lv_obj_set_hidden(am.t1_kicker, false);
            lv_obj_set_pos(am.t1_kicker, 48, 36);
            lv_label_set_text(am.t1_kicker, evt.kicker[0] ? evt.kicker : "SOLO");

            lv_obj_set_style_text_align(am.t1_headline, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_pos(am.t1_headline, 48, 104); // Start at slide-in origin
            lv_obj_set_width(am.t1_headline, 470);
            lv_label_set_text(am.t1_headline, "HOME RUN");

            lv_obj_set_hidden(am.t1_player, false);
            lv_obj_set_style_text_align(am.t1_player, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_pos(am.t1_player, 476, 146); // Start at slide-in origin
            lv_obj_set_width(am.t1_player, 352);
            lv_label_set_text(am.t1_player, evt.player_name);

            lv_obj_set_hidden(am.t1_divider, false);
            lv_obj_set_pos(am.t1_divider, 48, 220);

            lv_obj_set_hidden(am.t1_sub_left, false);
            lv_obj_set_style_text_align(am.t1_sub_left, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_style_text_color(am.t1_sub_left, lv_color_hex(theme.takeover_sub), 0);
            lv_obj_set_pos(am.t1_sub_left, 48, 242);
            lv_obj_set_width(am.t1_sub_left, 724);
            lv_label_set_text(am.t1_sub_left, evt.stat_line);

            lv_obj_set_hidden(am.t1_progress, false);
            lv_obj_set_size(am.t1_progress, 0, 3);
            // Signature 0 -> 820px delta-strip shutter wipe, 20s live hold (4.8s demo)
            const uint32_t hold_end = dur_t1_20s - 300;
            start_anim(am.t1_shutter, exec_t1_shutter_w, 0, UI_WIDTH, 300, 0, lv_anim_path_ease_out);
            start_anim(am.t1_headline, exec_y, 104, 72, 260, 220, lv_anim_path_ease_out);
            start_anim(am.t1_player, exec_x, 476, 420, 260, 260, lv_anim_path_ease_out);
            start_anim(am.t1_progress, exec_w, 0, UI_WIDTH, hold_end - 340, 320, lv_anim_path_linear);
            ui_pulse_team_bar(evt.tracked_is_home);
            ui_roll_score(evt.tracked_is_home, evt.tracked_is_home ? evt.home_runs : evt.away_runs, true);
            schedule_tier1_exit(hold_end, 300);
            break;
        }

        case EVT_TEAM_RUN: {
            // Promoted to Tier 1 Full-Screen Kinetic Takeover (20s live hold, 4.8s demo)
            s_fullscreen = true;
            prepare_tier1(theme);
            lv_obj_set_hidden(am.t1_kicker, false);
            lv_obj_set_pos(am.t1_kicker, 48, 36);
            if (evt.kicker[0]) {
                lv_label_set_text(am.t1_kicker, evt.kicker);
            } else {
                char kbuf[24];
                snprintf(kbuf, sizeof(kbuf), "%s SCORES", mlb_team_tricode_by_id(evt.tracked_team_id));
                lv_label_set_text(am.t1_kicker, kbuf);
            }

            lv_obj_set_style_text_align(am.t1_headline, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_pos(am.t1_headline, 48, 102); // Start at slide-in origin
            lv_obj_set_width(am.t1_headline, 540);
            lv_label_set_text(am.t1_headline, evt.runs_delta > 1 ? "RUNS SCORED" : "RUN SCORED");

            lv_obj_set_hidden(am.t1_badge, false);
            lv_obj_set_pos(am.t1_badge, 616, 94); // Start at slide-in origin
            char plus[8];
            snprintf(plus, sizeof(plus), "+%d", evt.runs_delta > 0 ? evt.runs_delta : 1);
            lv_label_set_text(am.t1_badge, plus);

            lv_obj_set_hidden(am.t1_player, false);
            lv_obj_set_style_text_align(am.t1_player, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_pos(am.t1_player, 108, 148); // Start at slide-in origin
            lv_obj_set_width(am.t1_player, 724);
            lv_label_set_text(am.t1_player, evt.player_name);

            lv_obj_set_hidden(am.t1_divider, false);
            lv_obj_set_pos(am.t1_divider, 48, 220);

            lv_obj_set_hidden(am.t1_sub_left, false);
            lv_obj_set_style_text_align(am.t1_sub_left, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_style_text_color(am.t1_sub_left, lv_color_hex(theme.takeover_fg), 0);
            lv_obj_set_pos(am.t1_sub_left, 48, 242);
            lv_obj_set_width(am.t1_sub_left, 410);
            lv_label_set_text(am.t1_sub_left, evt.secondary_line);

            lv_obj_set_hidden(am.t1_sub_right, false);
            lv_obj_set_style_text_align(am.t1_sub_right, LV_TEXT_ALIGN_RIGHT, 0);
            lv_obj_set_style_text_color(am.t1_sub_right, lv_color_hex(theme.takeover_sub), 0);
            lv_obj_set_pos(am.t1_sub_right, 468, 244);
            lv_obj_set_width(am.t1_sub_right, 304);
            lv_label_set_text(am.t1_sub_right, evt.stat_line);

            lv_obj_set_hidden(am.t1_progress, false);
            lv_obj_set_size(am.t1_progress, 0, 3);
            const uint32_t hold_end = dur_t1_20s - 300;
            start_anim(am.t1_shutter, exec_t1_shutter_w, 0, UI_WIDTH, 300, 0, lv_anim_path_ease_out);
            start_anim(am.t1_headline, exec_y, 102, 70, 260, 220, lv_anim_path_ease_out);
            start_anim(am.t1_badge, exec_y, 94, 54, 280, 240, lv_anim_path_overshoot);
            start_anim(am.t1_player, exec_x, 108, 48, 260, 260, lv_anim_path_ease_out);
            start_anim(am.t1_progress, exec_w, 0, UI_WIDTH, hold_end - 340, 320, lv_anim_path_linear);
            ui_pulse_team_bar(evt.tracked_is_home);
            ui_roll_score(evt.tracked_is_home, evt.tracked_is_home ? evt.home_runs : evt.away_runs, true);
            schedule_tier1_exit(hold_end, 300);
            break;
        }

        case EVT_GAME_WIN: {
            s_fullscreen = true;
            prepare_tier1(theme);
            lv_obj_set_style_text_align(am.t1_headline, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(am.t1_headline, 30, 86); // Start at slide-in origin
            lv_obj_set_width(am.t1_headline, 760);
            lv_label_set_text(am.t1_headline, theme.win_headline);

            lv_obj_set_hidden(am.t1_player, false);
            lv_obj_set_style_text_align(am.t1_player, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(am.t1_player, 40, 148);
            lv_obj_set_width(am.t1_player, 740);
            lv_label_set_text(am.t1_player, evt.stat_line);

            lv_obj_set_hidden(am.t1_sub_left, false);
            lv_obj_set_style_text_align(am.t1_sub_left, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_color(am.t1_sub_left, lv_color_hex(theme.takeover_sub), 0);
            lv_obj_set_pos(am.t1_sub_left, 40, 224);
            lv_obj_set_width(am.t1_sub_left, 740);
            lv_label_set_text(am.t1_sub_left, evt.secondary_line);

            lv_obj_set_hidden(am.t1_progress, false);
            lv_obj_set_size(am.t1_progress, 0, 3);
            const uint32_t hold_end = dur_t1_final - 320;
            start_anim(am.t1_shutter, exec_t1_shutter_w, 0, UI_WIDTH, 340, 0, lv_anim_path_ease_out);
            start_anim(am.t1_headline, exec_y, 86, 52, 280, 260, lv_anim_path_ease_out);
            start_anim(am.t1_progress, exec_w, 0, UI_WIDTH, hold_end - 380, 360, lv_anim_path_linear);
            schedule_tier1_exit(hold_end, 320);
            break;
        }

        case EVT_TEAM_TRIPLE_PLAY: {
            s_fullscreen = true;
            prepare_tier1(theme);
            lv_obj_set_style_text_align(am.t1_headline, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_pos(am.t1_headline, 30, 114); // Start at slide-in origin
            lv_obj_set_width(am.t1_headline, 760);
            lv_label_set_text(am.t1_headline, "TRIPLE PLAY");

            lv_obj_set_hidden(am.t1_sub_left, false);
            lv_obj_set_style_text_align(am.t1_sub_left, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_color(am.t1_sub_left, lv_color_hex(theme.takeover_sub), 0);
            lv_obj_set_pos(am.t1_sub_left, 40, 184);
            lv_obj_set_width(am.t1_sub_left, 740);
            lv_label_set_text(am.t1_sub_left, evt.secondary_line);

            lv_obj_set_hidden(am.t1_progress, false);
            lv_obj_set_size(am.t1_progress, 0, 3);
            // 20s live hold (4.8s demo), then retracts straight onto Between Innings!
            const uint32_t hold_end = dur_t1_20s - 300;
            start_anim(am.t1_shutter, exec_t1_shutter_w, 0, UI_WIDTH, 300, 0, lv_anim_path_ease_out);
            start_anim(am.t1_headline, exec_y, 114, 82, 260, 220, lv_anim_path_ease_out);
            start_anim(am.t1_progress, exec_w, 0, UI_WIDTH, hold_end - 340, 320, lv_anim_path_linear);
            schedule_tier1_exit(hold_end, 300);
            break;
        }

        // ==================== TIER 2: CONTEXTUAL ZONE ANIMATIONS ====================
        case EVT_OPP_HR: {
            // Deliberately restrained: NO full-screen takeover, quiet #141416 right-zone card
            prepare_tier2(actor_theme.accent_primary, false);
            lv_obj_set_hidden(am.t2_kicker, false);
            lv_obj_set_style_text_color(am.t2_kicker, lv_color_hex(COL_SUB_LT), 0);
            lv_obj_set_pos(am.t2_kicker, 26, 68);
            lv_label_set_text(am.t2_kicker, evt.kicker[0] ? evt.kicker : "OPP HOME RUN");

            lv_obj_set_hidden(am.t2_player, false);
            lv_obj_set_style_text_color(am.t2_player, lv_color_hex(COL_TEXT), 0);
            lv_obj_set_pos(am.t2_player, 26, 114);
            lv_label_set_text(am.t2_player, evt.player_name);

            lv_obj_set_hidden(am.t2_stat, false);
            lv_obj_set_style_text_color(am.t2_stat, lv_color_hex(COL_MUTED), 0);
            lv_obj_set_pos(am.t2_stat, 26, 162);
            lv_label_set_text(am.t2_stat, evt.stat_line);

            start_anim(am.t2_card, exec_x, kT2W, 0, 300, 0, lv_anim_path_ease_out);
            ui_roll_score(!evt.tracked_is_home, evt.tracked_is_home ? evt.away_runs : evt.home_runs, true);
            schedule_tier2_exit(fast_demo ? 2800 : 6000, false);
            break;
        }

        case EVT_TEAM_K:
        case EVT_TEAM_K_LOOKING: {
            bool looking = (evt.type == EVT_TEAM_K_LOOKING);
            prepare_tier2(theme.accent_primary, false);

            // Crisp geometric vector K (forward) or backwards ꓘ (mirrored) via lv_line!
            lv_obj_set_hidden(am.t2_k_box, false);
            lv_obj_set_pos(am.t2_k_box, 22, 58); // Start at slide-in origin
            const lv_point_precise_t (*pts)[2] = looking ? kPtsBackward : kPtsForward;
            for (int i = 0; i < 3; ++i) {
                lv_line_set_points(am.t2_k_lines[i], pts[i], 2);
                lv_obj_set_style_line_color(am.t2_k_lines[i], lv_color_hex(theme.accent_primary), 0);
            }

            lv_obj_set_hidden(am.t2_k_total, false);
            lv_obj_set_style_text_color(am.t2_k_total, lv_color_hex(theme.accent_primary), 0);
            lv_obj_set_pos(am.t2_k_total, 154, 78);
            lv_label_set_text(am.t2_k_total, evt.secondary_line);

            lv_obj_set_hidden(am.t2_player, false);
            lv_obj_set_style_text_color(am.t2_player, lv_color_hex(COL_TEXT), 0);
            lv_obj_set_pos(am.t2_player, 26, 184);
            lv_label_set_text(am.t2_player, evt.player_name);

            lv_obj_set_hidden(am.t2_stat, false);
            lv_obj_set_style_text_color(am.t2_stat, lv_color_hex(COL_MUTED), 0);
            lv_obj_set_pos(am.t2_stat, 26, 224);
            lv_label_set_text(am.t2_stat, evt.stat_line);

            lv_obj_set_hidden(am.t2_sub, false);
            lv_obj_set_pos(am.t2_sub, 26, 258);
            lv_label_set_text(am.t2_sub, looking ? "STRIKEOUT LOOKING" : "STRIKEOUT SWINGING");

            start_anim(am.t2_card, exec_x, kT2W, 0, 280, 0, lv_anim_path_ease_out);
            start_anim(am.t2_k_box, exec_y, 58, 34, 240, 200, lv_anim_path_overshoot);
            schedule_tier2_exit(fast_demo ? 2800 : 6000, false);
            break;
        }

        case EVT_TEAM_DP: {
            prepare_tier2(theme.accent_primary, false);
            lv_obj_set_hidden(am.t2_headline, false);
            lv_obj_set_style_text_font(am.t2_headline, &inter_semibold_34, 0);
            lv_obj_set_style_text_color(am.t2_headline, lv_color_hex(theme.accent_primary), 0);
            lv_obj_set_pos(am.t2_headline, 70, 94); // Start at slide-in origin
            lv_label_set_text(am.t2_headline, "DOUBLE PLAY");

            lv_obj_set_hidden(am.t2_stat, false);
            lv_obj_set_style_text_color(am.t2_stat, lv_color_hex(COL_TEXT), 0);
            lv_obj_set_pos(am.t2_stat, 26, 156);
            lv_label_set_text(am.t2_stat, evt.secondary_line);

            // Two-beat kinetic horizontal wipe: fast accent flash bar followed by text reveal
            lv_obj_set_hidden(am.t2_wipe_flash, false);
            lv_obj_set_style_bg_color(am.t2_wipe_flash, lv_color_hex(theme.accent_primary), 0);
            lv_obj_set_pos(am.t2_wipe_flash, 0, 0);
            lv_obj_set_size(am.t2_wipe_flash, 0, UI_HEIGHT);
            lv_obj_set_pos(am.t2_card, 0, 0);

            start_anim(am.t2_wipe_flash, exec_w, 0, kT2W, 190, 0, lv_anim_path_ease_out);
            start_anim(am.t2_wipe_flash, exec_x, 0, kT2W, 220, 200, lv_anim_path_ease_out);
            start_anim(am.t2_headline, exec_x, 70, 26, 240, 220, lv_anim_path_ease_out);
            schedule_tier2_exit(fast_demo ? 3000 : 7000, false);
            break;
        }

        case EVT_TEAM_SB: {
            prepare_tier2(COL_AMBER, false);
            // Center zone base highlight flash
            int bnum = (strcmp(evt.target_base, "3RD") == 0) ? 3 : 2;
            ui_flash_base(bnum);

            lv_obj_set_hidden(am.t2_kicker, false);
            lv_obj_set_style_text_color(am.t2_kicker, lv_color_hex(COL_AMBER), 0);
            lv_obj_set_pos(am.t2_kicker, 26, 48);
            lv_label_set_text(am.t2_kicker, "STOLEN BASE");

            lv_obj_set_hidden(am.t2_headline, false);
            lv_obj_set_style_text_font(am.t2_headline, &inter_bold_46, 0);
            lv_obj_set_style_text_color(am.t2_headline, lv_color_hex(COL_TEXT), 0);
            lv_obj_set_pos(am.t2_headline, 26, 86);
            lv_label_set_text(am.t2_headline, evt.target_base[0] ? evt.target_base : "2ND");

            lv_obj_set_hidden(am.t2_player, false);
            lv_obj_set_style_text_color(am.t2_player, lv_color_hex(COL_TEXT), 0);
            lv_obj_set_pos(am.t2_player, 26, 172);
            lv_label_set_text(am.t2_player, evt.player_name);

            // Fast left-to-right kinetic speed-bar wipe
            lv_obj_set_pos(am.t2_card, -(kT2W), 0);
            start_anim(am.t2_card, exec_x, -(kT2W), 0, 260, 0, lv_anim_path_ease_out);
            schedule_tier2_exit(fast_demo ? 2800 : 5500, false);
            break;
        }

        case EVT_TEAM_CS_DEF: {
            prepare_tier2(COL_CORAL, false);
            lv_obj_set_hidden(am.t2_kicker, false);
            lv_obj_set_style_text_color(am.t2_kicker, lv_color_hex(COL_CORAL), 0);
            lv_obj_set_pos(am.t2_kicker, 26, 54);
            lv_label_set_text(am.t2_kicker, "CAUGHT STEALING");

            lv_obj_set_hidden(am.t2_headline, false);
            lv_obj_set_style_text_font(am.t2_headline, &inter_semibold_34, 0);
            lv_obj_set_style_text_color(am.t2_headline, lv_color_hex(COL_TEXT), 0);
            lv_obj_set_pos(am.t2_headline, 26, 102);
            lv_label_set_text(am.t2_headline, evt.secondary_line[0] ? evt.secondary_line : "OUT AT 2ND");

            start_anim(am.t2_card, exec_x, kT2W, 0, 260, 0, lv_anim_path_ease_out);
            schedule_tier2_exit(fast_demo ? 2800 : 5500, false);
            break;
        }

        case EVT_TEAM_XBH: {
            prepare_tier2(theme.accent_primary, false);
            lv_obj_set_hidden(am.t2_headline, false);
            lv_obj_set_style_text_font(am.t2_headline, &inter_bold_46, 0);
            lv_obj_set_style_text_color(am.t2_headline, lv_color_hex(theme.accent_primary), 0);
            lv_obj_set_pos(am.t2_headline, 26, 62);
            lv_label_set_text(am.t2_headline, evt.headline[0] ? evt.headline : "DOUBLE");

            lv_obj_set_hidden(am.t2_player, false);
            lv_obj_set_style_text_color(am.t2_player, lv_color_hex(COL_TEXT), 0);
            lv_obj_set_pos(am.t2_player, 26, 146);
            lv_label_set_text(am.t2_player, evt.player_name);

            lv_obj_set_hidden(am.t2_stat, false);
            lv_obj_set_style_text_color(am.t2_stat, lv_color_hex(COL_MUTED), 0);
            lv_obj_set_pos(am.t2_stat, 26, 192);
            lv_label_set_text(am.t2_stat, evt.stat_line);

            start_anim(am.t2_card, exec_x, kT2W, 0, 280, 0, lv_anim_path_ease_out);
            schedule_tier2_exit(fast_demo ? 2600 : 6000, false);
            break;
        }

        case EVT_PITCHING_CHANGE: {
            prepare_tier2(actor_theme.accent_primary, true); // Vertical slide-in
            lv_obj_set_hidden(am.t2_kicker, false);
            lv_obj_set_style_text_color(am.t2_kicker, lv_color_hex(COL_MUTED), 0);
            lv_obj_set_pos(am.t2_kicker, 26, 66);
            lv_label_set_text(am.t2_kicker, "NOW PITCHING");

            lv_obj_set_hidden(am.t2_headline, false);
            lv_obj_set_style_text_font(am.t2_headline, &inter_semibold_34, 0);
            lv_obj_set_style_text_color(am.t2_headline, lv_color_hex(COL_TEXT), 0);
            lv_obj_set_pos(am.t2_headline, 26, 106);
            lv_label_set_text(am.t2_headline, evt.player_name);

            lv_obj_set_hidden(am.t2_stat, false);
            lv_obj_set_style_text_color(am.t2_stat, lv_color_hex(COL_SUB_LT), 0);
            lv_obj_set_pos(am.t2_stat, 26, 168);
            lv_label_set_text(am.t2_stat, evt.stat_line);

            start_anim(am.t2_card, exec_y, UI_HEIGHT, 0, 280, 0, lv_anim_path_ease_out);
            schedule_tier2_exit(fast_demo ? 3200 : 10000, true);
            break;
        }

        case EVT_GAME_LOSS: {
            // Dignified / Quiet: No celebration, no bright flash.
            prepare_tier2(COL_MUTED, false);
            lv_obj_set_hidden(am.t2_kicker, false);
            lv_obj_set_style_text_color(am.t2_kicker, lv_color_hex(COL_MUTED), 0);
            lv_obj_set_pos(am.t2_kicker, 26, 86);
            lv_label_set_text(am.t2_kicker, "FINAL");

            lv_obj_set_hidden(am.t2_headline, false);
            lv_obj_set_style_text_font(am.t2_headline, &inter_semibold_34, 0);
            lv_obj_set_style_text_color(am.t2_headline, lv_color_hex(COL_SUB_LT), 0);
            lv_obj_set_pos(am.t2_headline, 26, 128);
            lv_label_set_text(am.t2_headline, evt.stat_line);

            start_anim(am.t2_card, exec_x, kT2W, 0, 360, 0, lv_anim_path_ease_out);
            ui_slide_in_postgame();
            schedule_tier2_exit(fast_demo ? 2600 : 8000, false);
            break;
        }

        // ==================== TIER 3: QUIET OPPONENT, PLAY-BY-PLAY & REVIEW BANNERS ====================
        case EVT_OPP_RUN:
        case EVT_OPP_K:
        case EVT_OPP_SB:
        case EVT_OPP_DP:
        case EVT_OPP_CS:
        case EVT_PLAY_RESULT: {
            if (evt.type == EVT_OPP_RUN) {
                ui_roll_score(!evt.tracked_is_home, evt.tracked_is_home ? evt.away_runs : evt.home_runs, true);
            }
            uint32_t bar_col = evt.accent_override ? evt.accent_override : actor_theme.accent_primary;
            show_tier3_banner(evt.stat_line[0] ? evt.stat_line : event_type_name(evt.type),
                              bar_col, COL_SUB_LT,
                              fast_demo ? 2400 : 5000, true);
            break;
        }

        case EVT_CHALLENGE_REVIEW: {
            if (evt.review_in_progress) {
                show_tier3_banner("UNDER REVIEW", COL_AMBER, COL_AMBER, 2000, false);
                // If triggered from test bench / demo, automatically transition to OVERTURNED
                if (strncmp(evt.detail, "MOCK ", 5) == 0) {
                    s_phase_timer = lv_timer_create(review_phase2_cb, fast_demo ? 1800 : 2500, nullptr);
                    lv_timer_set_repeat_count(s_phase_timer, 1);
                } else {
                    // Live API review remains up until resolved or timeout (60s safety cap)
                    s_exit_timer = lv_timer_create(finish_animation_cb, 60000, nullptr);
                    lv_timer_set_repeat_count(s_exit_timer, 1);
                }
            } else {
                bool ov = evt.review_overturned;
                show_tier3_banner(ov ? "OVERTURNED" : "CALL STANDS",
                                  ov ? theme.accent_primary : COL_MUTED,
                                  ov ? theme.accent_primary : COL_MUTED,
                                  fast_demo ? 2500 : 8000, true);
            }
            break;
        }

        default:
            anim_cancel_all();
            if (on_done) on_done(evt.type, false);
            break;
    }
}

// ---------- Animation Demo Reel Controller ----------
void anim_demo_set_active(bool active) {
    s_demo_active = active;
    s_demo_step = 0;
    s_demo_next_ms = millis();
    if (!active) {
        if (display_lock(300)) {
            anim_cancel_all();
            display_unlock();
        }
    }
    Serial.printf("[ANIM] Demo Reel %s\n", active ? "STARTED" : "STOPPED");
}

bool anim_demo_is_active() {
    return s_demo_active;
}

void anim_demo_tick(uint16_t team_id, const ScorebugSnapshot& base_snap) {
    if (!s_demo_active || !s_enabled) return;
    if (s_running) return;
    if ((int32_t)(millis() - s_demo_next_ms) < 0) return;

    const DemoEntry& entry = kDemoReel[s_demo_step % kDemoCount];
    s_demo_step = (uint8_t)((s_demo_step + 1) % kDemoCount);

    ScorebugEvent evt = events_build_mock(entry.type, team_id, base_snap, entry.variant);
    if (display_lock(300)) {
        anim_trigger(evt, nullptr, true, nullptr);
        display_unlock();
    }
}
