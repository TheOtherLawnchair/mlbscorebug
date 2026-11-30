#include "wifi_portal.h"
#include "board_config.h"
#include "rtc_driver.h"

#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <DNSServer.h>
#include <time.h>
#include "esp_sntp.h"

static DNSServer s_dns;
static bool s_ap_active = false;
static bool s_ever_connected = false;
static bool s_mdns_started = false;
static bool s_ntp_started = false;
static volatile bool s_ntp_cb_fired = false;
static bool s_ntp_synced = false;
static bool s_time_jumped = false;
static bool s_ap_fallback_paused = false;
static bool s_prev_connected = false;
static uint32_t s_sta_connected_ms = 0;
static uint32_t s_sta_disconnected_since_ms = 0;
static uint32_t s_boot_wifi_start_ms = 0;
static uint32_t s_last_reconnect_ms = 0;
static uint32_t s_reconnect_backoff_ms = 3000;
static char s_active_ssid[64] = {0};
static char s_active_pass[64] = {0};
static char s_active_hostname[48] = {0};
static char s_active_tz[64] = {0};

static bool is_valid_ssid(const char* ssid) {
    if (!ssid || ssid[0] == '\0') return false;
    if (strncmp(ssid, "REPLACE_", 8) == 0) return false;
    if (strcmp(ssid, "YOUR_WIFI_SSID") == 0) return false;
    return true;
}

static void on_sntp_time_sync(struct timeval* tv) {
    (void)tv;
    s_ntp_cb_fired = true;
}

static const char* kPortalSsid = "Scorebug-Setup";
static const IPAddress kApIp(192, 168, 4, 1);
static const IPAddress kApMask(255, 255, 255, 0);

void wifi_portal_apply_tz(const char* tz_posix) {
    if (!tz_posix || !tz_posix[0]) return;
    strlcpy(s_active_tz, tz_posix, sizeof(s_active_tz));
    setenv("TZ", s_active_tz, 1);
    tzset();
    Serial.printf("[TIME] Applied POSIX TZ: %s\n", s_active_tz);
}

void wifi_portal_start_ap() {
    if (s_ap_active) return;
    Serial.println("[WIFI] Starting Captive Portal SoftAP: Scorebug-Setup (192.168.4.1)");
    WiFi.disconnect(true, false);
    delay(100);
    WiFi.mode(WIFI_AP_STA); // Keep STA active so portal can scan nearby Wi-Fi networks!
    WiFi.softAPConfig(kApIp, kApIp, kApMask);
    WiFi.softAP(kPortalSsid); // Open AP for frictionless family setup
    delay(150);
    s_dns.setErrorReplyCode(DNSReplyCode::NoError);
    s_dns.start(53, "*", kApIp);
    s_ap_active = true;
}

void wifi_portal_init(const DeviceConfig& cfg, bool force_portal) {
    strlcpy(s_active_ssid, cfg.wifi_ssid, sizeof(s_active_ssid));
    strlcpy(s_active_pass, cfg.wifi_pass, sizeof(s_active_pass));
    strlcpy(s_active_hostname, cfg.device_name, sizeof(s_active_hostname));
    wifi_portal_apply_tz(cfg.tz_posix);

    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    WiFi.setHostname(s_active_hostname);

    s_boot_wifi_start_ms = millis();
    s_sta_disconnected_since_ms = millis();
    s_last_reconnect_ms = 0;
    s_reconnect_backoff_ms = 3000;
    s_prev_connected = false;
    s_ap_fallback_paused = false;

    if (force_portal || !is_valid_ssid(s_active_ssid)) {
        Serial.println("[WIFI] Missing/placeholder credentials or rapid-boot trigger -> Captive Portal");
        wifi_portal_start_ap();
        return;
    }

    Serial.printf("[WIFI] Connecting to SSID \"%s\" (hostname=%s)...\n",
                  s_active_ssid, s_active_hostname);
    WiFi.mode(WIFI_STA);
    WiFi.begin(s_active_ssid, s_active_pass);
    s_last_reconnect_ms = millis();
}

void wifi_portal_connect_sta(const char* ssid, const char* pass) {
    if (s_ap_active) {
        s_dns.stop();
        WiFi.softAPdisconnect(true);
        s_ap_active = false;
    }
    strlcpy(s_active_ssid, ssid ? ssid : "", sizeof(s_active_ssid));
    strlcpy(s_active_pass, pass ? pass : "", sizeof(s_active_pass));

    s_boot_wifi_start_ms = millis();
    s_sta_disconnected_since_ms = millis();
    s_last_reconnect_ms = millis();
    s_reconnect_backoff_ms = 3000;
    s_prev_connected = false;

    Serial.printf("[WIFI] Connecting STA to \"%s\"...\n", s_active_ssid);
    WiFi.mode(WIFI_STA);
    WiFi.setHostname(s_active_hostname);
    WiFi.disconnect(false, false);
    WiFi.begin(s_active_ssid, s_active_pass);
}

void wifi_portal_pause_ap_fallback(bool paused) {
    s_ap_fallback_paused = paused;
}

void wifi_portal_reset_to_setup() {
    s_active_ssid[0] = '\0';
    s_active_pass[0] = '\0';
    s_ever_connected = false;
    s_prev_connected = false;
    s_sta_disconnected_since_ms = 0;
    s_ap_fallback_paused = false;
    wifi_portal_start_ap();
}

static void on_sta_connected() {
    s_ever_connected = true;
    s_sta_connected_ms = millis();
    s_sta_disconnected_since_ms = 0;
    s_reconnect_backoff_ms = 3000;

    Serial.printf("[WIFI] Connected! IP=%s RSSI=%ddBm\n",
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());

    if (!s_mdns_started && s_active_hostname[0]) {
        if (MDNS.begin(s_active_hostname)) {
            MDNS.addService("http", "tcp", 80);
            s_mdns_started = true;
            Serial.printf("[MDNS] Responder ready: http://%s.local\n", s_active_hostname);
        } else {
            Serial.println("[MDNS] Failed to start mDNS responder");
        }
    }

    if (!s_ntp_started) {
        sntp_set_time_sync_notification_cb(on_sntp_time_sync);
        configTzTime(s_active_tz, "pool.ntp.org", "time.nist.gov", "time.google.com");
        s_ntp_started = true;
        Serial.printf("[TIME] Started SNTP sync (TZ=%s)\n", s_active_tz);
    }
}

void wifi_portal_loop(DeviceConfig& cfg) {
    (void)cfg;
    const uint32_t now_ms = millis();

    if (s_ap_active) {
        s_dns.processNextRequest();
        return;
    }

    bool connected = (WiFi.status() == WL_CONNECTED);

    if (connected && !s_prev_connected) {
        on_sta_connected();
    } else if (!connected && s_prev_connected) {
        Serial.println("[WIFI] Link lost — entering reconnect backoff");
        s_sta_disconnected_since_ms = now_ms;
        s_last_reconnect_ms = now_ms;
        s_reconnect_backoff_ms = 3000;
    }
    s_prev_connected = connected;

    if (!connected) {
        if (s_sta_disconnected_since_ms == 0) {
            s_sta_disconnected_since_ms = now_ms;
        }
        // Automatic 90-second Captive Portal fallback on initial boot
        if (!s_ap_fallback_paused && !s_ever_connected &&
            (now_ms - s_boot_wifi_start_ms) >= WIFI_PORTAL_FALLBACK_MS) {
            Serial.println("[WIFI] 90s boot connection timeout — launching Captive Portal fallback");
            wifi_portal_start_ap();
            return;
        }

        // Exponential reconnect backoff (3s -> 6s -> 12s -> 30s)
        if (!s_ap_fallback_paused && (now_ms - s_last_reconnect_ms >= s_reconnect_backoff_ms)) {
            Serial.printf("[WIFI] Reconnecting to \"%s\" (backoff %us)...\n",
                          s_active_ssid, (unsigned)(s_reconnect_backoff_ms / 1000));
            WiFi.disconnect(false, false);
            WiFi.begin(s_active_ssid, s_active_pass);
            s_last_reconnect_ms = now_ms;
            s_reconnect_backoff_ms = (s_reconnect_backoff_ms < 30000) ? (s_reconnect_backoff_ms * 2) : 30000;
            if (s_reconnect_backoff_ms > 30000) s_reconnect_backoff_ms = 30000;
        }
        return;
    }

    // Handle genuine SNTP sync callback: update PCF85063 RTC and flag clock jump for MLB cache reset
    if (s_ntp_cb_fired) {
        s_ntp_cb_fired = false;
        time_t now_utc = time(nullptr);
        if (now_utc > 1735689600L) {
            struct tm local_tm = {};
            localtime_r(&now_utc, &local_tm);
            char buf[40];
            strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %Z", &local_tm);
            Serial.printf("[TIME] SNTP synced true local time: %s\n", buf);
            rtc_driver_write_utc(now_utc);
            if (!s_ntp_synced) {
                s_time_jumped = true;
            }
            s_ntp_synced = true;
        }
    }
}

bool wifi_portal_is_connected() {
    return !s_ap_active && (WiFi.status() == WL_CONNECTED);
}

bool wifi_portal_is_ap_active() {
    return s_ap_active;
}

bool wifi_portal_ntp_synced() {
    return s_ntp_synced;
}

bool wifi_portal_consume_time_jumped() {
    if (!s_time_jumped) return false;
    s_time_jumped = false;
    return true;
}

bool wifi_portal_time_valid() {
    // Prefer waiting up to 6s after STA connects so SNTP overrides any stale factory RTC clock;
    // after 6s, allow RTC fallback time if NTP is unreachable.
    if (s_ntp_synced) return time(nullptr) > 1735689600L;
    if (s_ever_connected && (millis() - s_sta_connected_ms < 6000)) return false;
    return time(nullptr) > 1735689600L;
}

bool wifi_portal_has_credentials() {
    return is_valid_ssid(s_active_ssid);
}

uint32_t wifi_portal_sta_disconnected_ms() {
    if (!is_valid_ssid(s_active_ssid)) return 0;
    if (!s_ap_active && WiFi.status() == WL_CONNECTED) return 0;
    if (s_sta_disconnected_since_ms == 0) return 0;
    return millis() - s_sta_disconnected_since_ms;
}

uint32_t wifi_portal_time_unsynced_ms() {
    if (s_ntp_synced) return 0;
    if (s_ap_active || WiFi.status() != WL_CONNECTED || s_sta_connected_ms == 0) return 0;
    return millis() - s_sta_connected_ms;
}

String wifi_portal_ip_str() {
    if (s_ap_active) return kApIp.toString();
    if (WiFi.status() == WL_CONNECTED) return WiFi.localIP().toString();
    return String("0.0.0.0");
}

int wifi_portal_rssi() {
    if (WiFi.status() == WL_CONNECTED) return WiFi.RSSI();
    return 0;
}
