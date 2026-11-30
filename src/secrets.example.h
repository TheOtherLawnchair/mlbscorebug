#pragma once

// Copy this file to src/secrets.h for local pre-provisioned builds (src/secrets.h is gitignored).
// Note: [env:universal_release] compiles cleanly WITHOUT src/secrets.h and uses Improv Wi-Fi
// + Captive Portal setup automatically on first boot.

// Optional override for OTA manifest base URL (leave blank to use platformio.ini default):
#define SECRET_OTA_MANIFEST_BASE_URL ""

// Local provisioning profile credentials (replace with your own when building local envs):
#define SECRET_ME_WIFI_SSID       ""
#define SECRET_ME_WIFI_PASS       ""

#define SECRET_BRO1_WIFI_SSID     ""
#define SECRET_BRO1_WIFI_PASS     ""

#define SECRET_BRO2_WIFI_SSID     ""
#define SECRET_BRO2_WIFI_PASS     ""

#define SECRET_FIL_WIFI_SSID      ""
#define SECRET_FIL_WIFI_PASS      ""
