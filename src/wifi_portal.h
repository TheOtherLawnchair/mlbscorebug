#pragma once

#include "config_store.h"
#include <stdbool.h>

// Initializes Wi-Fi subsystem. If force_portal is true, enters Captive Portal AP immediately;
// otherwise starts STA connection to cfg.wifi_ssid with automatic 90s Captive Portal fallback.
void wifi_portal_init(const DeviceConfig& cfg, bool force_portal);

// Call regularly from main loop to manage STA reconnect backoff, 90s fallback timer,
// NTP -> RTC sync, mDNS startup, and DNS captive portal processing when in AP mode.
void wifi_portal_loop(DeviceConfig& cfg);

// True if STA is currently connected with an IP address.
bool wifi_portal_is_connected();

// True if currently running Captive Portal SoftAP ("Scorebug-Setup").
bool wifi_portal_is_ap_active();

// True if NTP has synced at least once since boot (or RTC provided valid >=2025 time).
bool wifi_portal_time_valid();

// True specifically once SNTP has replied at least once since boot.
bool wifi_portal_ntp_synced();

// Returns true once (consuming the flag) when SNTP jumps system clock significantly
// (e.g. overriding a stale RTC value), so callers can reset caches and re-poll immediately.
bool wifi_portal_consume_time_jumped();

// Force-start Captive Portal AP on demand (e.g. from Serial/web command).
void wifi_portal_start_ap();

// Connect STA to supplied credentials (used by Improv Wi-Fi Serial provisioning).
void wifi_portal_connect_sta(const char* ssid, const char* pass);

// Pause/resume the 90s AP fallback timer (used during active Improv handshake).
void wifi_portal_pause_ap_fallback(bool paused);

// Clear runtime STA state and enter Captive Portal + Improv setup mode (for RESET_WIFI).
void wifi_portal_reset_to_setup();

// True if non-placeholder Wi-Fi credentials are configured.
bool wifi_portal_has_credentials();

// Milliseconds elapsed without STA connection (when credentials are configured), or 0 if connected/unconfigured.
uint32_t wifi_portal_sta_disconnected_ms();

// Milliseconds elapsed since STA connected without an SNTP response, or 0 if synced/disconnected.
uint32_t wifi_portal_time_unsynced_ms();

// Re-apply timezone POSIX string immediately when user changes TZ in settings.
void wifi_portal_apply_tz(const char* tz_posix);

// Returns STA IP string or AP IP string ("192.168.4.1").
String wifi_portal_ip_str();
int wifi_portal_rssi();
