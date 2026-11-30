#include "improv_serial.h"
#include "wifi_portal.h"

#include <Arduino.h>
#include <WiFi.h>
#include <string.h>
#include <stdio.h>
#include "esp_task_wdt.h"

#ifndef FW_VERSION
#define FW_VERSION "1.0.0"
#endif

// Improv Wi-Fi Serial v1 protocol constants (https://www.improv-wifi.com/serial/)
static constexpr uint8_t kImprovHeader[7] = {'I', 'M', 'P', 'R', 'O', 'V', 0x01};

enum ImprovPacketType : uint8_t {
    TYPE_CURRENT_STATE = 0x01,
    TYPE_ERROR_STATE   = 0x02,
    TYPE_RPC_COMMAND   = 0x03,
    TYPE_RPC_RESULT    = 0x04
};

enum ImprovState : uint8_t {
    STATE_READY        = 0x02,
    STATE_PROVISIONING = 0x03,
    STATE_PROVISIONED  = 0x04
};

enum ImprovError : uint8_t {
    ERR_NONE              = 0x00,
    ERR_INVALID_RPC       = 0x01,
    ERR_UNKNOWN_RPC       = 0x02,
    ERR_UNABLE_TO_CONNECT = 0x03,
    ERR_BAD_HOSTNAME      = 0x05,
    ERR_UNKNOWN           = 0xFF
};

enum ImprovCommand : uint8_t {
    CMD_WIFI_SETTINGS     = 0x01,
    CMD_GET_CURRENT_STATE = 0x02,
    CMD_GET_DEVICE_INFO   = 0x03,
    CMD_GET_WIFI_NETWORKS = 0x04
};

static SerialCliCallback s_cli_cb = nullptr;
static uint8_t s_rx_buf[280];
static size_t s_rx_len = 0;
static uint32_t s_last_rx_ms = 0;

// Non-blocking Wi-Fi provisioning state machine
static bool s_provisioning = false;
static uint32_t s_prov_start_ms = 0;
static bool s_prov_was_ap = false;
static char s_prov_ssid[64] = {0};
static char s_prov_pass[64] = {0};
static constexpr uint32_t kProvTimeoutMs = 18000;

static void send_packet(ImprovPacketType type, const uint8_t* payload, uint8_t len) {
    uint8_t frame[272];
    if ((size_t)len + 11 > sizeof(frame)) return;

    memcpy(frame, kImprovHeader, 7);
    frame[7] = (uint8_t)type;
    frame[8] = len;
    if (len > 0 && payload) {
        memcpy(frame + 9, payload, len);
    }

    uint32_t sum = 0;
    for (size_t i = 0; i < (size_t)(9 + len); ++i) {
        sum += frame[i];
    }
    frame[9 + len] = (uint8_t)(sum & 0xFF);
    frame[10 + len] = '\n';

    Serial.write(frame, (size_t)(11 + len));
    Serial.flush();
}

static void send_state(ImprovState st) {
    uint8_t b = (uint8_t)st;
    send_packet(TYPE_CURRENT_STATE, &b, 1);
}

static void send_error(ImprovError err) {
    uint8_t b = (uint8_t)err;
    send_packet(TYPE_ERROR_STATE, &b, 1);
}

static void send_rpc_result(ImprovCommand cmd, const char* const* strings, size_t count) {
    uint8_t payload[255];
    size_t total_str_bytes = 0;
    for (size_t i = 0; i < count; ++i) {
        size_t slen = strings[i] ? strlen(strings[i]) : 0;
        if (slen > 240) slen = 240;
        if (2 + total_str_bytes + 1 + slen > sizeof(payload)) break;
        total_str_bytes += 1 + slen;
    }

    payload[0] = (uint8_t)cmd;
    payload[1] = (uint8_t)total_str_bytes;
    size_t pos = 2;
    for (size_t i = 0; i < count; ++i) {
        const char* s = strings[i] ? strings[i] : "";
        size_t slen = strlen(s);
        if (slen > 240) slen = 240;
        if (pos + 1 + slen > sizeof(payload)) break;
        payload[pos++] = (uint8_t)slen;
        if (slen > 0) {
            memcpy(payload + pos, s, slen);
            pos += slen;
        }
    }
    send_packet(TYPE_RPC_RESULT, payload, (uint8_t)pos);
}

static void build_next_url(const DeviceConfig& cfg, char* out, size_t sz) {
    String ip = wifi_portal_ip_str();
    if (!cfg.setup_complete) {
        snprintf(out, sz, "http://%s/setup", ip.c_str());
    } else {
        snprintf(out, sz, "http://%s/", ip.c_str());
    }
}

static void handle_wifi_networks_rpc() {
    // Ensure STA interface is enabled for scanning
    wifi_mode_t mode = WiFi.getMode();
    if (mode == WIFI_OFF) {
        WiFi.mode(WIFI_STA);
    } else if (mode == WIFI_AP) {
        WiFi.mode(WIFI_AP_STA);
    }

    esp_task_wdt_reset();
    int n = WiFi.scanNetworks(false, false);
    esp_task_wdt_reset();

    // Deduplicate SSIDs (keeping strongest RSSI), capped at 16 results
    struct NetEntry {
        char ssid[36];
        int rssi;
        bool open;
    };
    NetEntry nets[16];
    int net_count = 0;

    for (int i = 0; i < n; ++i) {
        String ss = WiFi.SSID(i);
        if (ss.length() == 0) continue;
        int rssi = WiFi.RSSI(i);
        bool is_open = (WiFi.encryptionType(i) == WIFI_AUTH_OPEN);

        int existing = -1;
        for (int j = 0; j < net_count; ++j) {
            if (strcmp(nets[j].ssid, ss.c_str()) == 0) {
                existing = j;
                break;
            }
        }
        if (existing >= 0) {
            if (rssi > nets[existing].rssi) {
                nets[existing].rssi = rssi;
                nets[existing].open = is_open;
            }
        } else if (net_count < 16) {
            strlcpy(nets[net_count].ssid, ss.c_str(), sizeof(nets[net_count].ssid));
            nets[net_count].rssi = rssi;
            nets[net_count].open = is_open;
            net_count++;
        }
    }
    WiFi.scanDelete();

    for (int i = 0; i < net_count; ++i) {
        char rssi_buf[12];
        snprintf(rssi_buf, sizeof(rssi_buf), "%d", nets[i].rssi);
        const char* fields[3] = {
            nets[i].ssid,
            rssi_buf,
            nets[i].open ? "NO" : "YES"
        };
        send_rpc_result(CMD_GET_WIFI_NETWORKS, fields, 3);
    }
    // Empty terminator RPC result signals end of network list
    send_rpc_result(CMD_GET_WIFI_NETWORKS, nullptr, 0);
}

static void dispatch_improv_packet(DeviceConfig& cfg, uint8_t type, const uint8_t* data, uint8_t len) {
    if (type != TYPE_RPC_COMMAND || len < 2) {
        send_error(ERR_INVALID_RPC);
        return;
    }

    uint8_t cmd = data[0];
    uint8_t dlen = data[1];
    if ((size_t)(2 + dlen) > len) {
        send_error(ERR_INVALID_RPC);
        return;
    }
    const uint8_t* cdata = data + 2;

    switch (cmd) {
        case CMD_WIFI_SETTINGS: {
            if (dlen < 2) {
                send_error(ERR_INVALID_RPC);
                return;
            }
            uint8_t ssid_len = cdata[0];
            if ((size_t)(1 + ssid_len + 1) > dlen) {
                send_error(ERR_INVALID_RPC);
                return;
            }
            uint8_t pass_len = cdata[1 + ssid_len];
            if ((size_t)(1 + ssid_len + 1 + pass_len) > dlen) {
                send_error(ERR_INVALID_RPC);
                return;
            }

            size_t copy_s = ssid_len < sizeof(s_prov_ssid) - 1 ? ssid_len : sizeof(s_prov_ssid) - 1;
            memcpy(s_prov_ssid, cdata + 1, copy_s);
            s_prov_ssid[copy_s] = '\0';

            size_t copy_p = pass_len < sizeof(s_prov_pass) - 1 ? pass_len : sizeof(s_prov_pass) - 1;
            memcpy(s_prov_pass, cdata + 2 + ssid_len, copy_p);
            s_prov_pass[copy_p] = '\0';

            if (s_prov_ssid[0] == '\0') {
                send_error(ERR_INVALID_RPC);
                return;
            }

            s_prov_was_ap = wifi_portal_is_ap_active();
            s_provisioning = true;
            s_prov_start_ms = millis();

            send_error(ERR_NONE);
            send_state(STATE_PROVISIONING);

            wifi_portal_pause_ap_fallback(true);
            wifi_portal_connect_sta(s_prov_ssid, s_prov_pass);
            break;
        }

        case CMD_GET_CURRENT_STATE: {
            if (s_provisioning) {
                send_state(STATE_PROVISIONING);
            } else if (wifi_portal_is_connected()) {
                send_state(STATE_PROVISIONED);
                char url[64];
                build_next_url(cfg, url, sizeof(url));
                const char* urls[1] = {url};
                send_rpc_result(CMD_GET_CURRENT_STATE, urls, 1);
            } else {
                send_state(STATE_READY);
            }
            break;
        }

        case CMD_GET_DEVICE_INFO: {
            const char* info[4] = {
                "MLB Scorebug",
                FW_VERSION,
                "ESP32-S3",
                cfg.device_name[0] ? cfg.device_name : "scorebug"
            };
            send_rpc_result(CMD_GET_DEVICE_INFO, info, 4);
            break;
        }

        case CMD_GET_WIFI_NETWORKS: {
            handle_wifi_networks_rpc();
            break;
        }

        default:
            send_error(ERR_UNKNOWN_RPC);
            break;
    }
}

static bool is_improv_prefix(const uint8_t* buf, size_t len) {
    size_t check = len < sizeof(kImprovHeader) ? len : sizeof(kImprovHeader);
    for (size_t i = 0; i < check; ++i) {
        if (buf[i] != kImprovHeader[i]) return false;
    }
    return len > 0;
}

void improv_serial_init(SerialCliCallback cli_cb) {
    s_cli_cb = cli_cb;
    s_rx_len = 0;
    s_provisioning = false;
}

bool improv_serial_is_provisioning() {
    return s_provisioning;
}

void improv_serial_loop(DeviceConfig& cfg) {
    const uint32_t now_ms = millis();

    // 1. Advance active non-blocking Improv Wi-Fi provisioning
    if (s_provisioning) {
        if (wifi_portal_is_connected()) {
            s_provisioning = false;
            wifi_portal_pause_ap_fallback(false);

            strlcpy(cfg.wifi_ssid, s_prov_ssid, sizeof(cfg.wifi_ssid));
            strlcpy(cfg.wifi_pass, s_prov_pass, sizeof(cfg.wifi_pass));
            config_save(cfg);

            char url[64];
            build_next_url(cfg, url, sizeof(url));
            send_error(ERR_NONE);
            send_state(STATE_PROVISIONED);
            const char* urls[1] = {url};
            send_rpc_result(CMD_WIFI_SETTINGS, urls, 1);
            Serial.printf("[IMPROV] Provisioned! Saved Wi-Fi and returned Next URL: %s\n", url);
        } else if ((now_ms - s_prov_start_ms) >= kProvTimeoutMs) {
            s_provisioning = false;
            wifi_portal_pause_ap_fallback(false);
            send_error(ERR_UNABLE_TO_CONNECT);
            send_state(STATE_READY);
            Serial.println("[IMPROV] Provisioning timed out — unable to connect");
            if (s_prov_was_ap || !wifi_portal_has_credentials()) {
                wifi_portal_start_ap();
            } else {
                // Restore previously saved credentials
                wifi_portal_connect_sta(cfg.wifi_ssid, cfg.wifi_pass);
            }
        }
    }

    // 2. Drop stalled partial binary Improv packets (>1.5s without completion)
    if (s_rx_len > 0 && is_improv_prefix(s_rx_buf, s_rx_len) && (now_ms - s_last_rx_ms) > 1500) {
        s_rx_len = 0;
    }

    // 3. Consume incoming USB Serial bytes (multiplexing Improv binary frames + ASCII CLI lines)
    while (Serial.available() > 0) {
        uint8_t b = (uint8_t)Serial.read();
        s_last_rx_ms = now_ms;

        if (s_rx_len < sizeof(s_rx_buf) - 1) {
            s_rx_buf[s_rx_len++] = b;
        } else {
            s_rx_len = 0;
            continue;
        }

        // Check if current buffer matches Improv binary header prefix ("IMPROV\x01")
        if (is_improv_prefix(s_rx_buf, s_rx_len)) {
            if (s_rx_len >= 9) {
                uint8_t ptype = s_rx_buf[7];
                uint8_t dlen  = s_rx_buf[8];
                size_t total  = (size_t)10 + dlen;
                if (total > sizeof(s_rx_buf) - 1) {
                    send_error(ERR_INVALID_RPC);
                    s_rx_len = 0;
                    continue;
                }
                if (s_rx_len >= total) {
                    uint32_t sum = 0;
                    for (size_t i = 0; i < total - 1; ++i) sum += s_rx_buf[i];
                    uint8_t expected_csum = (uint8_t)(sum & 0xFF);
                    uint8_t actual_csum   = s_rx_buf[total - 1];
                    if (actual_csum == expected_csum) {
                        dispatch_improv_packet(cfg, ptype, s_rx_buf + 9, dlen);
                    } else {
                        send_error(ERR_INVALID_RPC);
                    }
                    // Discard consumed packet (plus optional immediate trailing CR/LF)
                    size_t rem = s_rx_len - total;
                    if (rem > 0) {
                        memmove(s_rx_buf, s_rx_buf + total, rem);
                    }
                    s_rx_len = rem;
                }
            }
            continue;
        }

        // Otherwise handle as newline-terminated ASCII Serial CLI line
        if (b == '\n') {
            // Strip trailing LF and CR
            while (s_rx_len > 0 && (s_rx_buf[s_rx_len - 1] == '\n' || s_rx_buf[s_rx_len - 1] == '\r')) {
                s_rx_len--;
            }
            s_rx_buf[s_rx_len] = '\0';
            if (s_rx_len > 0 && s_cli_cb) {
                s_cli_cb((const char*)s_rx_buf);
            }
            s_rx_len = 0;
        } else if (b == '\r' && s_rx_len == 1) {
            // Ignore bare CR between packets/commands
            s_rx_len = 0;
        }
    }
}
