#include <Arduino.h>
#include <WiFi.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_task_wdt.h"
#include "esp_heap_caps.h"

#include "board_config.h"
#include "config_store.h"
#include "mlb_teams.h"
#include "scorebug_model.h"
#include "rtc_driver.h"
#include "imu_driver.h"
#include "display/display_driver.h"
#include "ui/scorebug_ui.h"
#include "wifi_portal.h"
#include "improv_serial.h"
#include "mlb_api.h"
#include "mock_data.h"
#include "events.h"
#include "animations.h"
#include "ota_manager.h"
#include "web_server.h"

#ifndef FW_VERSION
#define FW_VERSION "1.0.0"
#endif

static DeviceConfig s_cfg;
static SemaphoreHandle_t s_snap_mux = nullptr;
static ScorebugSnapshot s_live_snap = {};
static ScorebugSnapshot s_shown_snap = {};
static ScorebugEvent s_pending_evt = {};
static volatile bool s_has_pending_evt = false;
static volatile DisplayMode s_mode = MODE_AUTO;
static volatile bool s_force_poll_now = true;
static volatile bool s_ui_dirty = true;
static bool s_lvgl_ready = false;
static bool s_rapid_boot_cleared = false;
static uint32_t s_last_good_poll_ms = 0;
static uint32_t s_boot_ms = 0;
static uint32_t s_cycle_last_ms = 0;
static uint8_t s_cycle_step = 0;
static int s_last_weekly_reboot_day = -1;
static uint32_t s_last_live_game_ms = 0;
static uint32_t s_tap_wake_until_ms = 0;

// Persistent (>3 min) diagnostic error tracking for remote troubleshooting
static constexpr uint32_t kErrorPersistMs = 180000UL;
static volatile uint32_t s_dns_fail_since_ms = 0;
static volatile uint32_t s_api_fail_since_ms = 0;
static char s_last_poll_status[96] = "Initializing";
static char s_active_error_code[16] = "";

static void compute_persistent_error_code(char* out, size_t sz) {
    const uint32_t now_ms = millis();
    if (wifi_portal_sta_disconnected_ms() >= kErrorPersistMs) {
        strlcpy(out, "ERR-WIFI", sz);
        return;
    }
    if (wifi_portal_is_connected()) {
        uint32_t dns_since = s_dns_fail_since_ms;
        if (dns_since != 0 && (now_ms - dns_since) >= kErrorPersistMs) {
            strlcpy(out, "ERR-DNS", sz);
            return;
        }
        if (wifi_portal_time_unsynced_ms() >= kErrorPersistMs) {
            strlcpy(out, "ERR-TIME", sz);
            return;
        }
        uint32_t api_since = s_api_fail_since_ms;
        if (api_since != 0 && (now_ms - api_since) >= kErrorPersistMs) {
            strlcpy(out, "ERR-API", sz);
            return;
        }
    }
    out[0] = '\0';
}

// Anti-Spoiler Broadcast Delay Ring Buffer (lives in 8MB PSRAM — 0 bytes internal SRAM!)
struct DelayedSnapSlot {
    uint32_t captured_ms;
    ScorebugSnapshot snap;
};
static constexpr uint8_t kDelayRingCap = 16;
static DelayedSnapSlot* s_delay_ring = nullptr;
static uint8_t s_delay_head = 0;
static uint8_t s_delay_count = 0;
static bool s_delay_seeded_game = false;
static uint32_t s_delay_game_pk = 0;

static void delay_ring_clear_locked() {
    s_delay_head = 0;
    s_delay_count = 0;
    s_delay_seeded_game = false;
    s_delay_game_pk = 0;
}

static void commit_live_snapshot_locked(const ScorebugSnapshot& src) {
    static ScorebugEvent detected;
    if (events_process_diff(s_live_snap, src, detected)) {
        if (!s_has_pending_evt || detected.priority >= s_pending_evt.priority) {
            s_pending_evt = detected;
            s_has_pending_evt = true;
        }
    }
    s_live_snap = src;
    s_live_snap.offseason_clock_enabled = s_cfg.offseason_clock_enabled;
    s_live_snap.stale_offline = false;
    s_ui_dirty = true;
}

static void delay_ring_push_or_commit(const ScorebugSnapshot& fresh) {
    if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(1000)) != pdTRUE) return;

    const uint8_t dly_sec = s_cfg.stream_delay_sec;
    const bool is_live_game = (fresh.state == STATE_LIVE || fresh.state == STATE_BETWEEN);

    if (dly_sec == 0 || !s_delay_ring || (!is_live_game && s_delay_count == 0)) {
        delay_ring_clear_locked();
        commit_live_snapshot_locked(fresh);
    } else if (!s_delay_seeded_game || s_delay_game_pk != fresh.game_pk) {
        // Commit first poll of a live game immediately so screen isn't blank on boot,
        // then buffer all subsequent updates by `stream_delay_sec`.
        delay_ring_clear_locked();
        s_delay_seeded_game = true;
        s_delay_game_pk = fresh.game_pk;
        commit_live_snapshot_locked(fresh);
    } else {
        if (s_delay_count >= kDelayRingCap) {
            s_delay_head = (uint8_t)((s_delay_head + 1) % kDelayRingCap);
            s_delay_count--;
        }
        uint8_t tail = (uint8_t)((s_delay_head + s_delay_count) % kDelayRingCap);
        s_delay_ring[tail].captured_ms = millis();
        s_delay_ring[tail].snap = fresh;
        s_delay_count++;
    }

    xSemaphoreGive(s_snap_mux);
}

static void delay_ring_drain_due() {
    if (!s_delay_ring) return;
    if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(200)) != pdTRUE) return;

    const uint32_t now_ms = millis();
    const uint32_t delay_ms = (uint32_t)s_cfg.stream_delay_sec * 1000UL;
    while (s_delay_count > 0) {
        DelayedSnapSlot& slot = s_delay_ring[s_delay_head];
        if (delay_ms > 0 && (uint32_t)(now_ms - slot.captured_ms) < delay_ms) {
            break;
        }
        s_delay_head = (uint8_t)((s_delay_head + 1) % kDelayRingCap);
        s_delay_count--;
        commit_live_snapshot_locked(slot.snap);
    }

    xSemaphoreGive(s_snap_mux);
}

// ---------- Helpers ----------
static void apply_night_dim_schedule() {
    const uint32_t now_ms = millis();
    if (s_shown_snap.state == STATE_LIVE || s_shown_snap.state == STATE_BETWEEN) {
        s_last_live_game_ms = now_ms;
    }

    if (!s_cfg.night_dim_enabled) {
        if (display_get_brightness() != s_cfg.brightness) {
            display_set_brightness(s_cfg.brightness);
        }
        return;
    }

    // Never cut off a live game, keep 20-min post-Final grace, and honor 60s double-tap wake!
    bool game_live  = (s_shown_snap.state == STATE_LIVE || s_shown_snap.state == STATE_BETWEEN);
    bool post_grace = (s_shown_snap.state == STATE_POSTGAME && s_last_live_game_ms != 0 &&
                       (now_ms - s_last_live_game_ms) < 20UL * 60UL * 1000UL);
    bool tap_wake   = (s_tap_wake_until_ms != 0 && (int32_t)(s_tap_wake_until_ms - now_ms) > 0);
    if (game_live || post_grace || tap_wake) {
        if (display_get_brightness() != s_cfg.brightness) {
            display_set_brightness(s_cfg.brightness);
            Serial.printf("[BL] Full brightness (%u%%) — %s\n", s_cfg.brightness,
                          tap_wake ? "tap wake" : (game_live ? "live game" : "post-game grace"));
        }
        return;
    }

    time_t now = time(nullptr);
    if (now < 1735689600L) return;
    struct tm lt = {};
    localtime_r(&now, &lt);
    uint16_t cur_min = (uint16_t)(lt.tm_hour * 60 + lt.tm_min);

    bool in_night = false;
    if (s_cfg.night_start_min > s_cfg.night_end_min) {
        in_night = (cur_min >= s_cfg.night_start_min || cur_min < s_cfg.night_end_min);
    } else if (s_cfg.night_start_min < s_cfg.night_end_min) {
        in_night = (cur_min >= s_cfg.night_start_min && cur_min < s_cfg.night_end_min);
    }

    uint8_t target = in_night ? s_cfg.night_brightness : s_cfg.brightness;
    if (display_get_brightness() != target) {
        display_set_brightness(target);
        Serial.printf("[BL] Scheduled brightness -> %u%% (night=%d)\n", target, (int)in_night);
    }
}

static void handle_double_tap() {
    if (!s_lvgl_ready) return;
    const uint32_t now_ms = millis();
    if (display_get_brightness() < s_cfg.brightness) {
        // Wake cleanly from Night Dim for 60 seconds
        s_tap_wake_until_ms = now_ms + 60000UL;
        display_set_brightness(s_cfg.brightness);
        Serial.printf("[IMU] Tap-to-wake -> %u%% brightness for 60s\n", s_cfg.brightness);
        return;
    }
    // Already awake -> toggle sleek Device Settings / .local URL + QR overlay
    if (display_lock(400)) {
        ui_toggle_device_info_overlay(
            s_cfg.device_name,
            wifi_portal_ip_str().c_str(),
            FW_VERSION,
            wifi_portal_rssi(),
            s_cfg.stream_delay_sec,
            s_cfg.postseason_auto_follow,
            mlb_team_accent_by_id(s_cfg.team_id),
            10000);
        display_unlock();
    }
}

static void check_preventive_weekly_reboot() {
    if (millis() < 24UL * 3600UL * 1000UL) return;
    if (s_shown_snap.state == STATE_LIVE || s_shown_snap.state == STATE_BETWEEN) return;
    if (ota_is_busy()) return;

    time_t now = time(nullptr);
    if (now < 1735689600L) return;
    struct tm lt = {};
    localtime_r(&now, &lt);
    if (lt.tm_wday == 0 && lt.tm_hour == 4 && lt.tm_min < 5 && lt.tm_yday != s_last_weekly_reboot_day) {
        s_last_weekly_reboot_day = lt.tm_yday;
        Serial.println("[SYS] Preventive weekly 4:00 AM maintenance reboot");
        delay(250);
        ESP.restart();
    }
}

static void on_mode_changed(DisplayMode new_mode) {
    anim_demo_set_active(false);
    if (display_lock(300)) {
        anim_cancel_all();
        ui_cancel_ambient_anims();
        display_unlock();
    }
    s_mode = new_mode;
    s_cycle_step = 0;
    s_cycle_last_ms = millis();
    if (new_mode == MODE_AUTO) {
        events_reset_baseline();
        if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(300)) == pdTRUE) {
            delay_ring_clear_locked();
            xSemaphoreGive(s_snap_mux);
        }
        s_force_poll_now = true;
    }
    s_ui_dirty = true;
    Serial.printf("[MODE] Switched to %s\n", display_mode_name(new_mode));
}

static void on_config_changed(bool wifi_changed, bool team_changed, bool tz_changed) {
    (void)wifi_changed;
    if (tz_changed) {
        wifi_portal_apply_tz(s_cfg.tz_posix);
        s_ui_dirty = true;
    }
    if (team_changed) {
        if (display_lock(300)) {
            anim_cancel_all();
            ui_cancel_ambient_anims();
            display_unlock();
        }
        mlb_api_reset_cache();
        events_reset_baseline();
        if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(300)) == pdTRUE) {
            delay_ring_clear_locked();
            xSemaphoreGive(s_snap_mux);
        }
        s_force_poll_now = true;
        s_ui_dirty = true;
        const MlbTeamInfo* ti = mlb_team_by_id(s_cfg.team_id);
        Serial.printf("[CFG] Tracked team switched to %u (%s, theme bg=#%06lX, win=\"%s\")\n",
                      s_cfg.team_id, ti->tricode, (unsigned long)ti->theme.takeover_bg, ti->theme.win_headline);
    } else {
        // Reflect clock / delay / postseason config edits right away without waiting for next poll
        if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(300)) == pdTRUE) {
            s_live_snap.offseason_clock_enabled = s_cfg.offseason_clock_enabled;
            if (s_cfg.stream_delay_sec == 0 && s_delay_count > 0) {
                // Flush buffered snapshots immediately when delay is turned off
                while (s_delay_count > 0) {
                    DelayedSnapSlot& slot = s_delay_ring[s_delay_head];
                    s_delay_head = (uint8_t)((s_delay_head + 1) % kDelayRingCap);
                    s_delay_count--;
                    commit_live_snapshot_locked(slot.snap);
                }
            }
            xSemaphoreGive(s_snap_mux);
        }
        s_ui_dirty = true;
    }
}

// Ensures a live scorebug backdrop is visible when testing contextual animations from off-season
static void ensure_live_preview_backdrop() {
    if (s_shown_snap.state != STATE_LIVE) {
        s_mode = MODE_PREVIEW_LIVE;
        mock_build_snapshot(MODE_PREVIEW_LIVE, s_cfg.team_id, s_shown_snap);
        if (display_lock(400)) {
            ui_render_snapshot(s_shown_snap, false);
            display_unlock();
        }
        web_server_set_runtime_info(s_mode, s_shown_snap.state, nullptr);
    }
}

// Stages the natural follow-up screen behind an opaque Tier 1 shutter right before exit in preview mode:
// - Triple Play -> Between Innings (MID 7TH)
// - Walk-Off / Game Win -> Post-Game (FINAL)
static void on_preview_before_exit(ScorebugEventType exiting_event) {
    if (s_mode == MODE_AUTO || anim_demo_is_active()) return;
    DisplayMode next_preview = s_mode;
    if (exiting_event == EVT_TEAM_TRIPLE_PLAY) {
        next_preview = MODE_PREVIEW_BETWEEN;
    } else if (exiting_event == EVT_TEAM_WALK_OFF || exiting_event == EVT_GAME_WIN) {
        next_preview = MODE_PREVIEW_POSTGAME_WIN;
    } else {
        return;
    }
    s_mode = next_preview;
    mock_build_snapshot(next_preview, s_cfg.team_id, s_shown_snap);
    // Called inside LVGL timer callback (display_lock already held!)
    ui_render_snapshot(s_shown_snap, false);
    web_server_set_runtime_info(s_mode, s_shown_snap.state, nullptr);
    Serial.printf("[ANIM] Staged %s behind exiting %s shutter\n",
                  display_mode_name(next_preview), event_type_name(exiting_event));
}

static void on_manual_anim_trigger(ScorebugEventType type, int variant) {
    if (!s_lvgl_ready || type == EVT_NONE) return;
    if (anim_demo_is_active()) {
        anim_demo_set_active(false);
    }
    ensure_live_preview_backdrop();

    // Build mock event relative to current displayed Live score (avoiding full-screen re-render!)
    static ScorebugSnapshot base;
    base = s_shown_snap;
    if (base.home_runs >= 9) base.home_runs = 4;
    if (base.away_runs >= 9) base.away_runs = 2;
    ScorebugEvent evt = events_build_mock(type, s_cfg.team_id, base, variant);
    s_shown_snap.home_runs = evt.home_runs;
    s_shown_snap.away_runs = evt.away_runs;

    if (display_lock(400)) {
        anim_trigger(evt, nullptr, false, on_preview_before_exit);
        display_unlock();
    }
}

static void on_demo_toggle(bool active) {
    if (!s_lvgl_ready) return;
    if (active) {
        ensure_live_preview_backdrop();
    }
    anim_demo_set_active(active);
}

// ---------- Dedicated Network / MLB API / OTA Task (Core 0) ----------
static void network_poll_task(void* arg) {
    (void)arg;
    esp_task_wdt_add(nullptr);
    uint32_t next_poll_ms = 0;
    uint32_t last_dns_probe_ms = 0;
    bool prev_wifi_ok = false;

    for (;;) {
        esp_task_wdt_reset();

        bool wifi_ok = wifi_portal_is_connected();
        if (!wifi_ok) {
            s_dns_fail_since_ms = 0;
            s_api_fail_since_ms = 0;
            if (prev_wifi_ok) {
                // Suppress celebratory burst on reconnect
                events_reset_baseline();
                if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(300)) == pdTRUE) {
                    delay_ring_clear_locked();
                    xSemaphoreGive(s_snap_mux);
                }
            }
            prev_wifi_ok = false;
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }
        prev_wifi_ok = true;

        // Release any anti-spoiler buffered snapshots whose delay has elapsed
        if (s_mode == MODE_AUTO) {
            delay_ring_drain_due();
        }

        ScreenState st = s_shown_snap.state;
        ota_network_tick(s_cfg, st);
        esp_task_wdt_reset();

        if (ota_is_busy()) {
            vTaskDelay(pdMS_TO_TICKS(250));
            continue;
        }

        if (wifi_portal_consume_time_jumped()) {
            mlb_api_reset_cache();
            events_reset_baseline();
            if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(300)) == pdTRUE) {
                delay_ring_clear_locked();
                xSemaphoreGive(s_snap_mux);
            }
            s_force_poll_now = true;
        }

        const uint32_t now_ms = millis();

        // While waiting for SNTP without valid RTC time, periodically probe DNS
        // so a router with no internet reports ERR-DNS instead of ERR-TIME.
        if (!wifi_portal_time_valid() && (now_ms - last_dns_probe_ms >= 30000)) {
            last_dns_probe_ms = now_ms;
            IPAddress resolved;
            if (WiFi.hostByName("statsapi.mlb.com", resolved) == 1) {
                s_dns_fail_since_ms = 0;
            } else if (s_dns_fail_since_ms == 0) {
                s_dns_fail_since_ms = now_ms;
            }
            esp_task_wdt_reset();
        }

        if (s_mode == MODE_AUTO && s_cfg.setup_complete && wifi_portal_time_valid() &&
            (s_force_poll_now || (int32_t)(now_ms - next_poll_ms) >= 0)) {
            s_force_poll_now = false;
            uint16_t tid = s_cfg.team_id;
            bool ps_follow = s_cfg.postseason_auto_follow;
            static ScorebugSnapshot fresh;
            memset(&fresh, 0, sizeof(fresh));
            bool ok = mlb_api_poll(tid, ps_follow, fresh);
            esp_task_wdt_reset();

            if (ok) {
                s_last_good_poll_ms = millis();
                s_dns_fail_since_ms = 0;
                s_api_fail_since_ms = 0;
                delay_ring_push_or_commit(fresh);

                uint32_t interval = mlb_api_poll_interval_ms(fresh);
                next_poll_ms = millis() + interval;

                snprintf(s_last_poll_status, sizeof(s_last_poll_status), "OK (%s, next %us%s)",
                         screen_state_name(fresh.state), (unsigned)(interval / 1000),
                         s_cfg.stream_delay_sec > 0 ? ", buffered" : "");
                web_server_set_runtime_info(s_mode, fresh.state, s_last_poll_status);

                Serial.printf("[NET] Poll OK | state=%s | heap=%uKB | psram=%uKB | stack_hwm=%uB | next=%us | delay=%us\n",
                              screen_state_name(fresh.state),
                              (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                              (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
                              (unsigned)uxTaskGetStackHighWaterMark(nullptr),
                              (unsigned)(interval / 1000),
                              (unsigned)s_cfg.stream_delay_sec);
            } else {
                next_poll_ms = millis() + 20000;
                const uint32_t fail_now = millis();
                if (mlb_api_last_error() == MLB_ERR_DNS) {
                    if (s_dns_fail_since_ms == 0) s_dns_fail_since_ms = fail_now;
                    s_api_fail_since_ms = 0;
                    strlcpy(s_last_poll_status, "DNS lookup failed — retrying", sizeof(s_last_poll_status));
                } else {
                    if (s_api_fail_since_ms == 0) s_api_fail_since_ms = fail_now;
                    s_dns_fail_since_ms = 0;
                    snprintf(s_last_poll_status, sizeof(s_last_poll_status),
                             "API error (HTTP %d) — retrying", mlb_api_last_http_code());
                }
                if (s_last_good_poll_ms > 0 && (fail_now - s_last_good_poll_ms) > STALE_DATA_THRESHOLD_MS) {
                    if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(500)) == pdTRUE) {
                        s_live_snap.stale_offline = true;
                        xSemaphoreGive(s_snap_mux);
                    }
                    s_ui_dirty = true;
                }
                web_server_set_runtime_info(s_mode, s_shown_snap.state, s_last_poll_status);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(250));
    }
}

// ---------- Serial Command Interface (coexists cleanly with Improv Wi-Fi Serial!) ----------
static void print_serial_help() {
    Serial.println("================ MLB Scorebug Console ================");
    Serial.println("  HELP                      List available commands");
    Serial.println("  STATUS                    Full device, Wi-Fi, OTA & MLB diagnostics");
    Serial.println("  SET_TEAM <team_id>        Switch MLB team (e.g. 147=NYY, 137=SFG, 119=LAD)");
    Serial.println("  SET_TZ <posix_tz>         Set POSIX timezone (e.g. EST5EDT,M3.2.0,M11.1.0)");
    Serial.println("  SET_CHANNEL <beta|stable> Switch OTA update channel");
    Serial.println("  FORCE_OTA                 Check configured OTA manifest & update if newer");
    Serial.println("  RESET_WIFI                Clear saved Wi-Fi & enter Setup mode");
    Serial.println("  REBOOT                    Clean software restart");
    Serial.println("  --- Preview & Debug ---");
    Serial.println("  AUTO | PREVIEW_* | ANIM <event|cancel|on|off> | DEMO <on|off>");
    Serial.println("  BRIGHT <0-100> | DELAY <0-90> | POLL | TAP | FLIP | IMU | PORTAL");
    Serial.println("======================================================");
}

static void on_serial_cli_command(const char* raw_line) {
    if (!raw_line) return;
    // Trim leading spaces
    while (*raw_line == ' ' || *raw_line == '\t') ++raw_line;
    if (*raw_line == '\0') return;
    const char* line = raw_line;

    if (strcasecmp(line, "HELP") == 0 || strcmp(line, "?") == 0) {
        print_serial_help();
    } else if (strcasecmp(line, "STATUS") == 0) {
        time_t now = time(nullptr);
        char tb[40] = "Unsynced";
        if (now > 1735689600L) {
            struct tm lt = {};
            localtime_r(&now, &lt);
            strftime(tb, sizeof(tb), "%Y-%m-%d %H:%M:%S %Z", &lt);
        }
        uint32_t up_s = millis() / 1000UL;
        uint32_t up_d = up_s / 86400UL;
        uint32_t up_h = (up_s % 86400UL) / 3600UL;
        uint32_t up_m = (up_s % 3600UL) / 60UL;
        uint32_t up_sec = up_s % 60UL;
        const MlbTeamInfo* ti = mlb_team_by_id(s_cfg.team_id);
        Serial.println("---------------- MLB Scorebug STATUS ----------------");
        Serial.printf("  Firmware   : v%s (partition=%s, rollback=%s)\n",
                      FW_VERSION, ota_running_partition_label(),
                      ota_is_rollback_confirmed() ? "verified" : "pending");
        Serial.printf("  OTA        : channel=%s | status=%s | url=%s\n",
                      s_cfg.ota_channel, ota_last_status(), s_cfg.ota_manifest_base_url);
        Serial.printf("  Wi-Fi      : %s | IP=%s | RSSI=%d dBm | mDNS=%s.local\n",
                      wifi_portal_is_connected() ? "CONNECTED"
                        : (wifi_portal_is_ap_active() ? "SETUP_AP" : "DISCONNECTED"),
                      wifi_portal_ip_str().c_str(), wifi_portal_rssi(), s_cfg.device_name);
        Serial.printf("  Team       : %u (%s — %s) | setup_complete=%s\n",
                      s_cfg.team_id, ti->tricode, ti->name,
                      s_cfg.setup_complete ? "true" : "false");
        Serial.printf("  Timezone   : %s | local_time=%s\n", s_cfg.tz_posix, tb);
        Serial.printf("  Memory     : free_heap=%u KB | free_psram=%u KB\n",
                      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                      (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
        Serial.printf("  Uptime     : %lud %02luh %02lum %02lus (%lu s)\n",
                      (unsigned long)up_d, (unsigned long)up_h,
                      (unsigned long)up_m, (unsigned long)up_sec, (unsigned long)up_s);
        Serial.printf("  Display    : mode=%s | state=%s | bright=%u%% | delay=%us\n",
                      display_mode_name(s_mode), screen_state_name(s_shown_snap.state),
                      s_cfg.brightness, s_cfg.stream_delay_sec);
        Serial.printf("  MLB API    : %s (last_http=%d, err=%s)\n",
                      s_last_poll_status, mlb_api_last_http_code(),
                      s_active_error_code[0] ? s_active_error_code : "NONE");
        Serial.println("-----------------------------------------------------");
    } else if (strncasecmp(line, "SET_TEAM ", 9) == 0 || strncasecmp(line, "TEAM ", 5) == 0) {
        const char* arg = (strncasecmp(line, "SET_TEAM ", 9) == 0) ? (line + 9) : (line + 5);
        uint16_t tid = (uint16_t)atoi(arg);
        const MlbTeamInfo* ti = mlb_team_by_id(tid);
        if (tid != 0 && ti->id == tid) {
            s_cfg.team_id = tid;
            s_cfg.setup_complete = true;
            config_save(s_cfg);
            on_config_changed(false, true, false);
            Serial.printf("[CMD] Team set to %u (%s — %s)\n", ti->id, ti->tricode, ti->name);
        } else {
            Serial.println("[CMD] Unknown MLB team ID (examples: 147=NYY, 137=SFG, 119=LAD, 111=BOS)");
        }
    } else if (strncasecmp(line, "SET_TZ ", 7) == 0) {
        const char* tz = line + 7;
        while (*tz == ' ') ++tz;
        if (*tz != '\0') {
            strlcpy(s_cfg.tz_posix, tz, sizeof(s_cfg.tz_posix));
            config_save(s_cfg);
            on_config_changed(false, false, true);
            Serial.printf("[CMD] Timezone saved: %s\n", s_cfg.tz_posix);
        } else {
            Serial.println("[CMD] Usage: SET_TZ <posix_tz> (e.g. PST8PDT,M3.2.0,M11.1.0)");
        }
    } else if (strncasecmp(line, "SET_CHANNEL ", 12) == 0) {
        const char* ch = line + 12;
        while (*ch == ' ') ++ch;
        if (strcasecmp(ch, "beta") == 0 || strcasecmp(ch, "stable") == 0) {
            strlcpy(s_cfg.ota_channel, (strcasecmp(ch, "beta") == 0) ? "beta" : "stable",
                    sizeof(s_cfg.ota_channel));
            config_save(s_cfg);
            Serial.printf("[CMD] OTA channel set to '%s' (base=%s)\n",
                          s_cfg.ota_channel, s_cfg.ota_manifest_base_url);
        } else {
            Serial.println("[CMD] Usage: SET_CHANNEL <beta|stable>");
        }
    } else if (strcasecmp(line, "FORCE_OTA") == 0 || strcasecmp(line, "OTA") == 0) {
        ota_request_check_now(false);
        Serial.printf("[CMD] Checking OTA manifest (%s/%s.json)...\n",
                      s_cfg.ota_manifest_base_url, s_cfg.ota_channel);
    } else if (strcasecmp(line, "RESET_WIFI") == 0) {
        config_reset_wifi(s_cfg);
        wifi_portal_reset_to_setup();
        s_dns_fail_since_ms = 0;
        s_api_fail_since_ms = 0;
        s_active_error_code[0] = '\0';
        web_server_set_error_code("");
        s_ui_dirty = true;
        Serial.println("[CMD] Wi-Fi credentials cleared — entered Setup mode (Improv + Scorebug-Setup AP)");
    } else if (strcasecmp(line, "REBOOT") == 0) {
        Serial.println("[CMD] Rebooting...");
        Serial.flush();
        delay(200);
        ESP.restart();
    } else if (strncasecmp(line, "MODE ", 5) == 0) {
        on_mode_changed(display_mode_from_name(line + 5));
    } else if (strncasecmp(line, "AUTO", 4) == 0 || strncasecmp(line, "PREVIEW_", 8) == 0) {
        on_mode_changed(display_mode_from_name(line));
    } else if (strncasecmp(line, "ANIM ", 5) == 0) {
        const char* arg = line + 5;
        if (strcasecmp(arg, "cancel") == 0 || strcasecmp(arg, "stop") == 0) {
            on_demo_toggle(false);
            if (display_lock(300)) { anim_cancel_all(); display_unlock(); }
        } else if (strcasecmp(arg, "on") == 0) {
            s_cfg.animations_enabled = true;
            config_save(s_cfg);
            if (display_lock(300)) { anim_set_enabled(true); display_unlock(); }
            Serial.println("[CMD] Animations enabled");
        } else if (strcasecmp(arg, "off") == 0) {
            s_cfg.animations_enabled = false;
            config_save(s_cfg);
            if (display_lock(300)) { anim_set_enabled(false); display_unlock(); }
            Serial.println("[CMD] Animations disabled");
        } else {
            char ename[36] = "";
            int variant = 0;
            sscanf(arg, "%35s %d", ename, &variant);
            ScorebugEventType et = event_type_from_name(ename);
            if (et != EVT_NONE) {
                on_manual_anim_trigger(et, variant);
            } else {
                Serial.printf("[CMD] Unknown animation '%s'\n", ename);
            }
        }
    } else if (strncasecmp(line, "DEMO ", 5) == 0) {
        bool on = (strcasecmp(line + 5, "on") == 0 || strcmp(line + 5, "1") == 0);
        on_demo_toggle(on);
    } else if (strncasecmp(line, "BRIGHT ", 7) == 0) {
        int b = constrain(atoi(line + 7), 0, 100);
        s_cfg.brightness = (uint8_t)b;
        display_set_brightness(s_cfg.brightness);
        config_save(s_cfg);
        Serial.printf("[CMD] Brightness set to %u%%\n", s_cfg.brightness);
    } else if (strcasecmp(line, "POLL") == 0) {
        s_force_poll_now = true;
        Serial.println("[CMD] Forced immediate MLB poll");
    } else if (strcasecmp(line, "PORTAL") == 0) {
        wifi_portal_start_ap();
        s_ui_dirty = true;
    } else if (strcasecmp(line, "TAP") == 0 || strcasecmp(line, "INFO") == 0) {
        handle_double_tap();
    } else if (strcasecmp(line, "FLIP") == 0) {
        if (display_lock(400)) {
            display_set_flipped(!display_is_flipped());
            display_unlock();
        }
    } else if (strncasecmp(line, "DELAY ", 6) == 0) {
        int d = constrain(atoi(line + 6), 0, 90);
        s_cfg.stream_delay_sec = (uint8_t)d;
        config_save(s_cfg);
        on_config_changed(false, false, false);
        Serial.printf("[CMD] Stream delay set to %us\n", s_cfg.stream_delay_sec);
    } else if (strncasecmp(line, "NOHIT ", 6) == 0) {
        int nh = constrain(atoi(line + 6), 0, 2);
        ensure_live_preview_backdrop();
        s_shown_snap.no_hitter_state = (uint8_t)nh;
        s_shown_snap.no_hitter_team_id = s_cfg.team_id;
        if (display_lock(400)) {
            ui_render_snapshot(s_shown_snap, false);
            display_unlock();
        }
        Serial.printf("[CMD] Preview No-Hitter state -> %d\n", nh);
    } else if (strcasecmp(line, "IMU") == 0) {
        ImuStatus im = imu_driver_get_status();
        Serial.printf("[IMU] present=%d addr=0x%02X id=0x%02X accel=(%.3f, %.3f, %.3f)g imu_flip=%d disp_flip=%d auto=%d\n",
                      (int)im.present, im.i2c_addr, im.chip_id, im.ax_g, im.ay_g, im.az_g,
                      (int)im.flipped_180, (int)display_is_flipped(), (int)s_cfg.imu_auto_flip);
    } else {
        Serial.printf("[CMD] Unknown command '%s'. Type HELP for available commands.\n", line);
    }
}

void setup() {
    Serial.begin(115200);
    delay(400);
    s_boot_ms = millis();

    Serial.println("\n====================================================");
    Serial.printf("  MLB Live Scorebug Fleet v%s (ESP32-S3-LCD-3.16)\n", FW_VERSION);
    Serial.println("====================================================");

    esp_task_wdt_config_t wdt_cfg = {};
    wdt_cfg.timeout_ms = WDT_TIMEOUT_SECONDS * 1000;
    wdt_cfg.idle_core_mask = (1 << 0);
    wdt_cfg.trigger_panic = true;
    if (esp_task_wdt_reconfigure(&wdt_cfg) != ESP_OK) {
        esp_task_wdt_init(&wdt_cfg);
    }
    esp_task_wdt_add(nullptr);

    bool force_portal = config_check_and_bump_rapid_boot();
    config_init_and_load(s_cfg);
    ota_init(ui_show_ota_progress);

    rtc_driver_init();
    imu_driver_init();
    wifi_portal_apply_tz(s_cfg.tz_posix);
    rtc_driver_seed_system_clock();

    s_snap_mux = xSemaphoreCreateMutex();
    s_delay_ring = (DelayedSnapSlot*)heap_caps_calloc(kDelayRingCap, sizeof(DelayedSnapSlot), MALLOC_CAP_SPIRAM);
    if (display_init(s_cfg.brightness)) {
        if (display_lock(2000)) {
            if (s_cfg.imu_auto_flip && imu_driver_available()) {
                display_set_flipped(imu_driver_is_flipped());
            }
            ui_init();
            anim_init(ui_get_overlay_layer());
            anim_set_enabled(s_cfg.animations_enabled);

            s_shown_snap.state = STATE_BOOT;
            if (s_cfg.wifi_ssid[0] != '\0') {
                snprintf(s_shown_snap.boot_status, sizeof(s_shown_snap.boot_status),
                         "CONNECTING TO %s...", s_cfg.wifi_ssid);
            } else {
                strlcpy(s_shown_snap.boot_status, "STARTING WI-FI SETUP...", sizeof(s_shown_snap.boot_status));
            }
            ui_render_snapshot(s_shown_snap, false);
            display_unlock();
            s_lvgl_ready = true;
        }
    }

    improv_serial_init(on_serial_cli_command);
    wifi_portal_init(s_cfg, force_portal);
    web_server_init(&s_cfg, on_mode_changed, on_config_changed, on_manual_anim_trigger, on_demo_toggle);

    mlb_api_init();
    events_reset_baseline();
    xTaskCreatePinnedToCore(network_poll_task, "net_poll", 12288, nullptr, 3, nullptr, 0);

    Serial.printf("[BOOT] Setup complete | free heap=%uKB | free PSRAM=%uKB\n",
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

void loop() {
    esp_task_wdt_reset();

    const uint32_t now_ms = millis();

    if (!s_rapid_boot_cleared && (now_ms - s_boot_ms >= RAPID_BOOT_CLEAR_MS)) {
        config_clear_rapid_boot_counter();
        s_rapid_boot_cleared = true;
    }

    ota_check_confirm_rollback(wifi_portal_is_connected(), s_lvgl_ready);

    wifi_portal_loop(s_cfg);
    web_server_loop();
    improv_serial_loop(s_cfg);

    // Poll QMI8658 IMU at ~50Hz on Core 1 (same thread as RTC I2C — zero Wire contention!)
    bool imu_orient_changed = false;
    bool imu_double_tap = false;
    imu_driver_poll(s_cfg.imu_auto_flip, imu_orient_changed, imu_double_tap);
    if (imu_orient_changed && s_lvgl_ready) {
        if (display_lock(400)) {
            display_set_flipped(imu_driver_is_flipped());
            display_unlock();
        }
    }
    if (imu_double_tap) {
        handle_double_tap();
    }

    if (ota_is_busy()) {
        delay(20);
        return;
    }

    // Advance Animation Demo Reel if active
    if (s_lvgl_ready && anim_demo_is_active()) {
        anim_demo_tick(s_cfg.team_id, s_shown_snap);
    }

    // Handle PREVIEW_CYCLE 10-second rotation
    if (s_mode == MODE_PREVIEW_CYCLE && !anim_demo_is_active() && (now_ms - s_cycle_last_ms >= 10000)) {
        s_cycle_last_ms = now_ms;
        s_cycle_step = (s_cycle_step + 1) % mock_cycle_step_count();
        s_ui_dirty = true;
    }

    static bool prev_ap = false;
    static bool prev_conn = false;
    static bool prev_setup_ok = true;
    bool cur_ap = wifi_portal_is_ap_active();
    bool cur_conn = wifi_portal_is_connected();
    if (cur_ap != prev_ap || cur_conn != prev_conn || s_cfg.setup_complete != prev_setup_ok) {
        prev_ap = cur_ap;
        prev_conn = cur_conn;
        prev_setup_ok = s_cfg.setup_complete;
        s_ui_dirty = true;
    }

    if (s_ui_dirty && s_lvgl_ready) {
        s_ui_dirty = false;
        static ScorebugSnapshot to_show;
        static ScorebugEvent fire_evt;
        memset(&to_show, 0, sizeof(to_show));
        memset(&fire_evt, 0, sizeof(fire_evt));
        bool have_evt = false;

        if (cur_ap) {
            to_show.state = STATE_CAPTIVE_PORTAL;
        } else if (s_mode == MODE_AUTO && cur_conn && !s_cfg.setup_complete) {
            to_show.state = STATE_SETUP_TEAM;
            strlcpy(to_show.setup_ip, wifi_portal_ip_str().c_str(), sizeof(to_show.setup_ip));
            strlcpy(to_show.setup_mdns, s_cfg.device_name, sizeof(to_show.setup_mdns));
        } else if (s_mode == MODE_AUTO) {
            if (xSemaphoreTake(s_snap_mux, pdMS_TO_TICKS(200)) == pdTRUE) {
                to_show = s_live_snap;
                if (s_has_pending_evt) {
                    fire_evt = s_pending_evt;
                    s_has_pending_evt = false;
                    have_evt = true;
                }
                xSemaphoreGive(s_snap_mux);
            }
            if (to_show.state == STATE_BOOT) {
                snprintf(to_show.boot_status, sizeof(to_show.boot_status),
                         cur_conn ? "LOADING MLB DATA..." : "CONNECTING TO WI-FI...");
            }
        } else {
            DisplayMode effective = (s_mode == MODE_PREVIEW_CYCLE)
                                        ? mock_cycle_mode_for_step(s_cycle_step)
                                        : s_mode;
            mock_build_snapshot(effective, s_cfg.team_id, to_show);
        }
        strlcpy(to_show.error_code, s_active_error_code, sizeof(to_show.error_code));

        s_shown_snap = to_show;
        web_server_set_runtime_info(s_mode, s_shown_snap.state, nullptr);

        if (display_lock(500)) {
            // Update underlying screen silently behind an active full-screen Tier 1 takeover
            // (so Triple Play retracts straight onto Between Innings, and Win/Walk-Off onto Post-Game!).
            const bool fs_active = anim_is_fullscreen();
            ui_render_snapshot(s_shown_snap, s_cfg.animations_enabled && !fs_active);
            if (have_evt && s_cfg.animations_enabled) {
                // Never let lower-priority live events (e.g. inning change, pitching change, or
                // post-walkoff Game Win) cut short a 20s or 3m Tier 1 celebration!
                if (!anim_is_running() || fire_evt.priority >= anim_current_priority()) {
                    anim_trigger(fire_evt, nullptr, false, nullptr);
                } else {
                    Serial.printf("[ANIM] Suppressed %s (prio=%u) while %s (prio=%u) is active\n",
                                  event_type_name(fire_evt.type), fire_evt.priority,
                                  event_type_name(anim_current_event()), anim_current_priority());
                }
            }
            display_unlock();
        }
    }

    static uint32_t last_1s_ms = 0;
    if (now_ms - last_1s_ms >= 1000) {
        last_1s_ms = now_ms;
        char next_err[16];
        compute_persistent_error_code(next_err, sizeof(next_err));
        if (strcmp(next_err, s_active_error_code) != 0) {
            strlcpy(s_active_error_code, next_err, sizeof(s_active_error_code));
            web_server_set_error_code(s_active_error_code);
            s_ui_dirty = true;
            if (s_active_error_code[0]) {
                Serial.printf("[DIAG] Persistent error active (>3m): %s\n", s_active_error_code);
            } else {
                Serial.println("[DIAG] Error condition cleared");
            }
        }
        if (s_lvgl_ready &&
            (s_shown_snap.state == STATE_PREGAME ||
             s_shown_snap.state == STATE_ST_OFFDAY ||
             s_shown_snap.state == STATE_OFFSEASON)) {
            if (display_lock(200)) {
                ui_tick_countdowns(s_shown_snap);
                display_unlock();
            }
        }
        apply_night_dim_schedule();
        check_preventive_weekly_reboot();
    }

    delay(10);
}
