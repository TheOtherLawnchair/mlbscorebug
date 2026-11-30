#include "ota_manager.h"
#include "board_config.h"

#include <Arduino.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <ArduinoJson.h>
#include "esp_ota_ops.h"
#include "esp_task_wdt.h"
#include "mbedtls/sha256.h"
#include <time.h>

#ifndef FW_VERSION
#define FW_VERSION "1.0.0"
#endif

static OtaProgressCallback s_progress_cb = nullptr;
static bool s_rollback_confirmed = false;
static bool s_pending_verify = false;
static volatile bool s_check_requested = false;
static volatile bool s_force_update = false;
static volatile bool s_busy = false;
static bool s_boot_check_done = false;
static int s_last_scheduled_day = -1;
static char s_last_status[96] = "Idle";
static char s_running_part[24] = "app0";

static void set_status(const char* msg) {
    strlcpy(s_last_status, msg ? msg : "", sizeof(s_last_status));
    Serial.printf("[OTA] %s\n", s_last_status);
}

// SemVer 2.0 comparison supporting pre-release suffixes (e.g. 1.0.0-beta.1 < 1.0.0-beta.2 < 1.0.0)
// Returns >0 if a > b, 0 if equal, <0 if a < b.
static int compare_semver(const char* a, const char* b) {
    if (!a) a = "";
    if (!b) b = "";
    if (a[0] == 'v' || a[0] == 'V') ++a;
    if (b[0] == 'v' || b[0] == 'V') ++b;

    int a1 = 0, a2 = 0, a3 = 0;
    int b1 = 0, b2 = 0, b3 = 0;
    sscanf(a, "%d.%d.%d", &a1, &a2, &a3);
    sscanf(b, "%d.%d.%d", &b1, &b2, &b3);
    if (a1 != b1) return (a1 > b1) ? 1 : -1;
    if (a2 != b2) return (a2 > b2) ? 1 : -1;
    if (a3 != b3) return (a3 > b3) ? 1 : -1;

    const char* pa = strchr(a, '-');
    const char* pb = strchr(b, '-');
    if (!pa && !pb) return 0;
    if (!pa && pb)  return 1;   // Stable (1.0.0) > Pre-release (1.0.0-beta.N)
    if (pa && !pb)  return -1;  // Pre-release < Stable

    // Both have pre-release tags (e.g. "-beta.1" vs "-beta.10")
    ++pa; ++pb;
    while (*pa && *pb) {
        if (*pa >= '0' && *pa <= '9' && *pb >= '0' && *pb <= '9') {
            long na = strtol(pa, (char**)&pa, 10);
            long nb = strtol(pb, (char**)&pb, 10);
            if (na != nb) return (na > nb) ? 1 : -1;
        } else {
            if (*pa != *pb) return ((unsigned char)*pa > (unsigned char)*pb) ? 1 : -1;
            ++pa; ++pb;
        }
    }
    if (*pa) return 1;
    if (*pb) return -1;
    return 0;
}

void ota_init(OtaProgressCallback progress_cb) {
    s_progress_cb = progress_cb;
    const esp_partition_t* running = esp_ota_get_running_partition();
    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    esp_err_t st_err = running ? esp_ota_get_state_partition(running, &state) : ESP_FAIL;
    if (running) {
        strlcpy(s_running_part, running->label, sizeof(s_running_part));
        Serial.printf("[OTA] Running partition: %s (offset=0x%lx, size=%luKB, ota_state=%d, fw=%s)\n",
                      running->label, (unsigned long)running->address,
                      (unsigned long)(running->size / 1024),
                      (st_err == ESP_OK) ? (int)state : -1, FW_VERSION);
    }
    if (st_err == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
        s_pending_verify = true;
        s_rollback_confirmed = false;
        Serial.println("[OTA] New OTA image pending 60s stability verification before cancelling rollback");
    } else {
        s_rollback_confirmed = true;
    }
}

void ota_check_confirm_rollback(bool wifi_connected, bool lvgl_ready) {
    if (s_rollback_confirmed || !s_pending_verify) return;
    if (!wifi_connected || !lvgl_ready) return;
    if (millis() < OTA_STABILITY_CONFIRM_MS) return;

    esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    if (err == ESP_OK) {
        s_rollback_confirmed = true;
        s_pending_verify = false;
        Serial.println("[OTA] Stability verified (60s + Wi-Fi + LVGL) — app marked valid, rollback cancelled!");
    } else {
        Serial.printf("[OTA] esp_ota_mark_app_valid_cancel_rollback error: %s\n", esp_err_to_name(err));
    }
}

bool ota_is_busy() { return s_busy; }
bool ota_is_rollback_confirmed() { return s_rollback_confirmed; }
const char* ota_last_status() { return s_last_status; }
const char* ota_running_partition_label() { return s_running_part; }

void ota_request_check_now(bool force) {
    s_force_update = force;
    s_check_requested = true;
}

static bool perform_https_ota(const DeviceConfig& cfg, bool force) {
    if (cfg.ota_manifest_base_url[0] == '\0') {
        set_status("Skipped (manifest URL not configured)");
        return false;
    }

    s_busy = true;
    char manifest_url[256];
    size_t blen = strlen(cfg.ota_manifest_base_url);
    bool trailing_slash = (blen > 0 && cfg.ota_manifest_base_url[blen - 1] == '/');
    snprintf(manifest_url, sizeof(manifest_url), "%s%s%s.json",
             cfg.ota_manifest_base_url, trailing_slash ? "" : "/",
             cfg.ota_channel[0] ? cfg.ota_channel : "stable");

    Serial.printf("[OTA] Checking manifest: %s\n", manifest_url);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(15);

    HTTPClient http;
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.setConnectTimeout(12000);
    http.setTimeout(15000);

    if (!http.begin(client, manifest_url)) {
        set_status("HTTP begin failed for manifest");
        s_busy = false;
        return false;
    }

    esp_task_wdt_reset();
    int code = http.GET();
    if (code != HTTP_CODE_OK) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Manifest fetch failed (HTTP %d)", code);
        set_status(buf);
        http.end();
        s_busy = false;
        return false;
    }

    String payload = http.getString();
    http.end();

    JsonDocument doc;
    DeserializationError jerr = deserializeJson(doc, payload);
    if (jerr) {
        set_status("Manifest JSON parse error");
        s_busy = false;
        return false;
    }

    const char* remote_ver = doc["version"] | "";
    const char* bin_url    = doc["url"] | "";
    const char* expected_sha = doc["sha256"] | "";

    if (!remote_ver[0] || !bin_url[0]) {
        set_status("Manifest missing version or url");
        s_busy = false;
        return false;
    }

    if (!force && compare_semver(remote_ver, FW_VERSION) <= 0) {
        char buf[80];
        snprintf(buf, sizeof(buf), "Up to date (current %s, remote %s)", FW_VERSION, remote_ver);
        set_status(buf);
        s_busy = false;
        return false;
    }

    Serial.printf("[OTA] Update available: %s -> %s (%s)\n", FW_VERSION, remote_ver, bin_url);
    if (s_progress_cb) s_progress_cb(0, "CONNECTING");

    HTTPClient bin_http;
    bin_http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    bin_http.setConnectTimeout(15000);
    bin_http.setTimeout(25000);

    if (!bin_http.begin(client, bin_url)) {
        set_status("HTTP begin failed for binary");
        s_busy = false;
        return false;
    }

    esp_task_wdt_reset();
    int bcode = bin_http.GET();
    if (bcode != HTTP_CODE_OK) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Binary fetch failed (HTTP %d)", bcode);
        set_status(buf);
        bin_http.end();
        s_busy = false;
        return false;
    }

    int total_len = bin_http.getSize();
    if (total_len <= 0) {
        set_status("Invalid Content-Length for OTA binary");
        bin_http.end();
        s_busy = false;
        return false;
    }

    if (!Update.begin((size_t)total_len, U_FLASH)) {
        set_status("Update.begin() failed — insufficient OTA slot?");
        bin_http.end();
        s_busy = false;
        return false;
    }

    mbedtls_sha256_context sha_ctx;
    mbedtls_sha256_init(&sha_ctx);
    mbedtls_sha256_starts(&sha_ctx, 0);

    NetworkClient* stream = bin_http.getStreamPtr();
    uint8_t buf[4096];
    int written = 0;
    int last_pct = -1;
    uint32_t last_data_ms = millis();

    while (written < total_len) {
        esp_task_wdt_reset();
        size_t avail = stream->available();
        if (avail > 0) {
            size_t to_read = (avail > sizeof(buf)) ? sizeof(buf) : avail;
            int n = stream->readBytes(buf, to_read);
            if (n > 0) {
                last_data_ms = millis();
                mbedtls_sha256_update(&sha_ctx, buf, (size_t)n);
                if (Update.write(buf, (size_t)n) != (size_t)n) {
                    set_status("Update.write() failed");
                    Update.abort();
                    mbedtls_sha256_free(&sha_ctx);
                    bin_http.end();
                    s_busy = false;
                    return false;
                }
                written += n;
                int pct = (int)((int64_t)written * 100 / total_len);
                if (pct != last_pct) {
                    last_pct = pct;
                    if (s_progress_cb) {
                        char st[32];
                        snprintf(st, sizeof(st), "v%s", remote_ver);
                        s_progress_cb((uint8_t)pct, st);
                    }
                }
            }
        } else {
            if (!bin_http.connected() || (millis() - last_data_ms > 20000)) {
                set_status("OTA download stalled/disconnected");
                Update.abort();
                mbedtls_sha256_free(&sha_ctx);
                bin_http.end();
                s_busy = false;
                return false;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }

    bin_http.end();

    // Verify SHA-256 checksum if provided in manifest
    uint8_t hash[32];
    mbedtls_sha256_finish(&sha_ctx, hash);
    mbedtls_sha256_free(&sha_ctx);

    char actual_sha[65];
    for (int i = 0; i < 32; ++i) {
        snprintf(actual_sha + i * 2, 3, "%02x", hash[i]);
    }
    actual_sha[64] = '\0';

    if (expected_sha[0] != '\0' && strcasecmp(expected_sha, actual_sha) != 0) {
        Serial.printf("[OTA] SHA-256 mismatch! expected=%s actual=%s\n", expected_sha, actual_sha);
        set_status("SHA-256 verification failed — aborted");
        Update.abort();
        s_busy = false;
        return false;
    }

    if (!Update.end(true)) {
        set_status("Update.end() failed");
        s_busy = false;
        return false;
    }

    if (s_progress_cb) s_progress_cb(100, "REBOOTING");
    set_status("OTA complete — rebooting into new partition");
    delay(600);
    ESP.restart();
    return true;
}

void ota_network_tick(const DeviceConfig& cfg, ScreenState current_state) {
    if (s_busy) return;

    // Manual trigger takes precedence (even if a game is live, user explicitly clicked it)
    if (s_check_requested) {
        bool force = s_force_update;
        s_check_requested = false;
        s_force_update = false;
        perform_https_ota(cfg, force);
        return;
    }

    // Never interrupt a live game with background scheduled checks
    const bool game_active = (current_state == STATE_LIVE || current_state == STATE_BETWEEN);
    if (game_active) return;

    // 1. One-time boot check delayed 2 minutes
    if (!s_boot_check_done && millis() >= OTA_BOOT_CHECK_DELAY_MS) {
        s_boot_check_done = true;
        perform_https_ota(cfg, false);
        return;
    }

    // 2. Daily overnight check at ~3:30 AM local time
    time_t now_utc = time(nullptr);
    if (now_utc > 1735689600L) {
        struct tm lt = {};
        localtime_r(&now_utc, &lt);
        if (lt.tm_hour == 3 && lt.tm_min >= 30 && lt.tm_min < 40 && lt.tm_yday != s_last_scheduled_day) {
            s_last_scheduled_day = lt.tm_yday;
            perform_https_ota(cfg, false);
        }
    }
}
