#include "config_store.h"
#include "board_config.h"
#include <Preferences.h>
#include <string.h>

// Allow [env:universal_release] and community builds to compile cleanly WITHOUT src/secrets.h!
#if !defined(UNIVERSAL_RELEASE_BUILD) && __has_include("secrets.h")
  #include "secrets.h"
#endif

static const char* kNvsNs = "scorebug";
static const char* kKeyInit = "init_v1";
static const char* kKeyBootCnt = "boot_cnt";

#ifndef DEFAULT_TEAM_ID
#define DEFAULT_TEAM_ID 147
#endif

#ifndef DEFAULT_TZ_POSIX
#define DEFAULT_TZ_POSIX "EST5EDT,M3.2.0,M11.1.0"
#endif

#ifndef DEFAULT_DEVICE_NAME
#define DEFAULT_DEVICE_NAME "scorebug"
#endif

#ifndef DEFAULT_OTA_CHANNEL
#define DEFAULT_OTA_CHANNEL "stable"
#endif

#ifndef DEFAULT_OTA_MANIFEST_BASE_URL
#define DEFAULT_OTA_MANIFEST_BASE_URL "https://theotherlawnchair.github.io/mlbscorebug/ota"
#endif

#ifndef DEFAULT_SETUP_COMPLETE
#define DEFAULT_SETUP_COMPLETE 0
#endif

#ifndef SECRET_OTA_MANIFEST_BASE_URL
#define SECRET_OTA_MANIFEST_BASE_URL ""
#endif
#ifndef SECRET_ME_WIFI_SSID
#define SECRET_ME_WIFI_SSID ""
#define SECRET_ME_WIFI_PASS ""
#endif
#ifndef SECRET_BRO1_WIFI_SSID
#define SECRET_BRO1_WIFI_SSID ""
#define SECRET_BRO1_WIFI_PASS ""
#endif
#ifndef SECRET_BRO2_WIFI_SSID
#define SECRET_BRO2_WIFI_SSID ""
#define SECRET_BRO2_WIFI_PASS ""
#endif
#ifndef SECRET_FIL_WIFI_SSID
#define SECRET_FIL_WIFI_SSID ""
#define SECRET_FIL_WIFI_PASS ""
#endif

// Select Wi-Fi credentials from secrets.h (when present) based on platformio.ini profile flag
#if defined(UNIVERSAL_RELEASE_BUILD)
  #define PROFILE_WIFI_SSID ""
  #define PROFILE_WIFI_PASS ""
#elif defined(DEVICE_PROFILE_BRO1_NYY_ET)
  #define PROFILE_WIFI_SSID SECRET_BRO1_WIFI_SSID
  #define PROFILE_WIFI_PASS SECRET_BRO1_WIFI_PASS
#elif defined(DEVICE_PROFILE_BRO2_NYY_ET)
  #define PROFILE_WIFI_SSID SECRET_BRO2_WIFI_SSID
  #define PROFILE_WIFI_PASS SECRET_BRO2_WIFI_PASS
#elif defined(DEVICE_PROFILE_FIL_SFG_PT)
  #define PROFILE_WIFI_SSID SECRET_FIL_WIFI_SSID
  #define PROFILE_WIFI_PASS SECRET_FIL_WIFI_PASS
#else
  #define PROFILE_WIFI_SSID SECRET_ME_WIFI_SSID
  #define PROFILE_WIFI_PASS SECRET_ME_WIFI_PASS
#endif

static void populate_defaults(DeviceConfig& cfg) {
    memset(&cfg, 0, sizeof(cfg));
    strlcpy(cfg.wifi_ssid, PROFILE_WIFI_SSID, sizeof(cfg.wifi_ssid));
    strlcpy(cfg.wifi_pass, PROFILE_WIFI_PASS, sizeof(cfg.wifi_pass));
    cfg.team_id = DEFAULT_TEAM_ID;
    strlcpy(cfg.tz_posix, DEFAULT_TZ_POSIX, sizeof(cfg.tz_posix));
    strlcpy(cfg.device_name, DEFAULT_DEVICE_NAME, sizeof(cfg.device_name));
    strlcpy(cfg.ota_channel, DEFAULT_OTA_CHANNEL, sizeof(cfg.ota_channel));
    const char* ota_url = (SECRET_OTA_MANIFEST_BASE_URL[0] != '\0')
                              ? SECRET_OTA_MANIFEST_BASE_URL
                              : DEFAULT_OTA_MANIFEST_BASE_URL;
    strlcpy(cfg.ota_manifest_base_url, ota_url, sizeof(cfg.ota_manifest_base_url));
    cfg.brightness = 85;
    cfg.night_dim_enabled = true;
    cfg.night_start_min = 23 * 60 + 30; // 23:30
    cfg.night_end_min = 6 * 60 + 30;    // 06:30
    cfg.night_brightness = 0;           // Off at night by default
    cfg.animations_enabled = true;
    cfg.stream_delay_sec = 0;           // 0 = live/cable; 35-55s for streaming TV
    cfg.postseason_auto_follow = true;
    cfg.offseason_clock_enabled = true; // Switches to Spring Training countdown <=30 days out
    cfg.imu_auto_flip = true;
    cfg.setup_complete = (DEFAULT_SETUP_COMPLETE != 0);
}

void config_init_and_load(DeviceConfig& cfg) {
    Preferences prefs;
    prefs.begin(kNvsNs, false);

    bool initialized = prefs.getBool(kKeyInit, false);
    if (!initialized) {
        Serial.println("[CFG] First boot detected — seeding NVS from compile-time defaults");
        populate_defaults(cfg);
        prefs.end();
        config_save(cfg);
        return;
    }

    populate_defaults(cfg);
    prefs.getString("wifi_ssid", cfg.wifi_ssid, sizeof(cfg.wifi_ssid));
    prefs.getString("wifi_pass", cfg.wifi_pass, sizeof(cfg.wifi_pass));
    cfg.team_id = prefs.getUShort("team_id", cfg.team_id);
    prefs.getString("tz_posix", cfg.tz_posix, sizeof(cfg.tz_posix));
    prefs.getString("device_name", cfg.device_name, sizeof(cfg.device_name));
    prefs.getString("ota_channel", cfg.ota_channel, sizeof(cfg.ota_channel));
    prefs.getString("ota_url", cfg.ota_manifest_base_url, sizeof(cfg.ota_manifest_base_url));
    // Auto-backfill default GitHub Pages OTA URL if an older board had empty ota_url in NVS
    bool needs_backfill = false;
    if (cfg.ota_manifest_base_url[0] == '\0' && DEFAULT_OTA_MANIFEST_BASE_URL[0] != '\0') {
        strlcpy(cfg.ota_manifest_base_url, DEFAULT_OTA_MANIFEST_BASE_URL, sizeof(cfg.ota_manifest_base_url));
        needs_backfill = true;
    }
    cfg.brightness = prefs.getUChar("brightness", cfg.brightness);
    if (cfg.brightness > 100) cfg.brightness = 100;
    cfg.night_dim_enabled = prefs.getBool("night_dim", cfg.night_dim_enabled);
    cfg.night_start_min = prefs.getUShort("night_start", cfg.night_start_min);
    cfg.night_end_min = prefs.getUShort("night_end", cfg.night_end_min);
    cfg.night_brightness = prefs.getUChar("night_br", cfg.night_brightness);
    if (cfg.night_brightness > 100) cfg.night_brightness = 0;
    cfg.animations_enabled = prefs.getBool("anim_en", cfg.animations_enabled);
    cfg.stream_delay_sec = prefs.getUChar("stream_dly", cfg.stream_delay_sec);
    if (cfg.stream_delay_sec > 90) cfg.stream_delay_sec = 90;
    cfg.postseason_auto_follow = prefs.getBool("ps_follow", cfg.postseason_auto_follow);
    cfg.offseason_clock_enabled = prefs.getBool("os_clock", cfg.offseason_clock_enabled);
    cfg.imu_auto_flip = prefs.getBool("imu_flip", cfg.imu_auto_flip);
    // Existing boards initialized before setup_ok existed default to true so they aren't interrupted
    cfg.setup_complete = prefs.getBool("setup_ok", true);

    prefs.end();
    if (needs_backfill) {
        config_save(cfg);
    }
    Serial.printf("[CFG] Loaded NVS: device=%s team=%u tz=%s ch=%s br=%u%% anim=%d delay=%us ps=%d clk=%d flip=%d setup=%d\n",
                  cfg.device_name, cfg.team_id, cfg.tz_posix, cfg.ota_channel,
                  cfg.brightness, (int)cfg.animations_enabled,
                  cfg.stream_delay_sec, (int)cfg.postseason_auto_follow,
                  (int)cfg.offseason_clock_enabled, (int)cfg.imu_auto_flip,
                  (int)cfg.setup_complete);
}

bool config_save(const DeviceConfig& cfg) {
    Preferences prefs;
    if (!prefs.begin(kNvsNs, false)) {
        Serial.println("[CFG] ERROR: failed to open NVS namespace");
        return false;
    }
    prefs.putString("wifi_ssid", cfg.wifi_ssid);
    prefs.putString("wifi_pass", cfg.wifi_pass);
    prefs.putUShort("team_id", cfg.team_id);
    prefs.putString("tz_posix", cfg.tz_posix);
    prefs.putString("device_name", cfg.device_name);
    prefs.putString("ota_channel", cfg.ota_channel);
    prefs.putString("ota_url", cfg.ota_manifest_base_url);
    prefs.putUChar("brightness", cfg.brightness);
    prefs.putBool("night_dim", cfg.night_dim_enabled);
    prefs.putUShort("night_start", cfg.night_start_min);
    prefs.putUShort("night_end", cfg.night_end_min);
    prefs.putUChar("night_br", cfg.night_brightness);
    prefs.putBool("anim_en", cfg.animations_enabled);
    prefs.putUChar("stream_dly", cfg.stream_delay_sec > 90 ? 90 : cfg.stream_delay_sec);
    prefs.putBool("ps_follow", cfg.postseason_auto_follow);
    prefs.putBool("os_clock", cfg.offseason_clock_enabled);
    prefs.putBool("imu_flip", cfg.imu_auto_flip);
    prefs.putBool("setup_ok", cfg.setup_complete);
    prefs.putBool(kKeyInit, true);
    prefs.end();
    Serial.println("[CFG] Saved configuration to NVS");
    return true;
}

bool config_reset_wifi(DeviceConfig& cfg) {
    cfg.wifi_ssid[0] = '\0';
    cfg.wifi_pass[0] = '\0';
    bool ok = config_save(cfg);
    Serial.println("[CFG] Cleared saved Wi-Fi credentials");
    return ok;
}

bool config_check_and_bump_rapid_boot() {
    esp_reset_reason_t reason = esp_reset_reason();
    Preferences prefs;
    prefs.begin(kNvsNs, false);

    if (reason == ESP_RST_SW) {
        prefs.putUChar(kKeyBootCnt, 0);
        prefs.end();
        return false;
    }

    uint8_t cnt = prefs.getUChar(kKeyBootCnt, 0) + 1;
    if (cnt >= RAPID_BOOT_THRESHOLD) {
        Serial.printf("[CFG] Rapid boot threshold reached (%u/%u) — forcing Captive Portal!\n",
                      cnt, RAPID_BOOT_THRESHOLD);
        prefs.putUChar(kKeyBootCnt, 0);
        prefs.end();
        return true;
    }

    prefs.putUChar(kKeyBootCnt, cnt);
    prefs.end();
    Serial.printf("[CFG] Rapid boot counter: %u/%u (clears after %us uptime)\n",
                  cnt, RAPID_BOOT_THRESHOLD, RAPID_BOOT_CLEAR_MS / 1000);
    return false;
}

void config_clear_rapid_boot_counter() {
    Preferences prefs;
    prefs.begin(kNvsNs, false);
    uint8_t cnt = prefs.getUChar(kKeyBootCnt, 0);
    if (cnt != 0) {
        prefs.putUChar(kKeyBootCnt, 0);
        Serial.println("[CFG] Uptime healthy — cleared rapid boot counter");
    }
    prefs.end();
}

uint8_t config_get_rapid_boot_counter() {
    Preferences prefs;
    prefs.begin(kNvsNs, true);
    uint8_t cnt = prefs.getUChar(kKeyBootCnt, 0);
    prefs.end();
    return cnt;
}

void config_factory_reset(DeviceConfig& cfg) {
    Preferences prefs;
    prefs.begin(kNvsNs, false);
    prefs.clear();
    prefs.end();
    populate_defaults(cfg);
    config_save(cfg);
    Serial.println("[CFG] Factory reset completed");
}
