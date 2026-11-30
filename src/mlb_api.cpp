#include "mlb_api.h"
#include "mlb_teams.h"

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "esp_heap_caps.h"
#include "esp_task_wdt.h"
#include <time.h>
#include <ctype.h>
#include <math.h>

// Custom PSRAM allocator for ArduinoJson v7 so API parsing never fragments internal SRAM
struct SpiRamAllocator : ArduinoJson::Allocator {
    void* allocate(size_t size) override {
        return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    void deallocate(void* pointer) override {
        heap_caps_free(pointer);
    }
    void* reallocate(void* ptr, size_t new_size) override {
        return heap_caps_realloc(ptr, new_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
};

static SpiRamAllocator s_psram_alloc;

// Cached seasonal metadata (refreshed every 6 hours or when team changes)
struct SeasonCache {
    uint16_t team_id;
    uint32_t fetched_ms;
    time_t next_st_utc;
    char next_st_matchup[40];
    char next_st_date_venue[60];
    time_t opening_day_utc;
    char opening_day_matchup[40];
    char opening_day_date_str[24];
    char opening_day_venue[44];
    StandingRow standings[5];
    uint8_t standings_count;
    char tracked_wl[16];
    char tracked_streak[10];
    char tracked_rank_ord[8];
    uint32_t standings_fetched_ms;
};

static SeasonCache s_cache = {};
static uint32_t s_last_final_game_pk = 0;
static time_t s_last_final_seen_utc = 0;
static uint32_t s_ps_sticky_pk = 0;
static uint32_t s_ps_final_pk = 0;
static time_t s_ps_final_seen_utc = 0;
static MlbPollError s_last_err = MLB_ERR_NONE;
static int s_last_http_code = 0;

MlbPollError mlb_api_last_error() { return s_last_err; }
int mlb_api_last_http_code() { return s_last_http_code; }
const char* mlb_api_last_error_str() {
    switch (s_last_err) {
        case MLB_ERR_DNS: return "DNS";
        case MLB_ERR_API: return "API";
        default:          return "OK";
    }
}

void mlb_api_init() {
    memset(&s_cache, 0, sizeof(s_cache));
    s_last_err = MLB_ERR_NONE;
    s_last_http_code = 0;
}

void mlb_api_reset_cache() {
    memset(&s_cache, 0, sizeof(s_cache));
    s_last_final_game_pk = 0;
    s_last_final_seen_utc = 0;
    s_ps_sticky_pk = 0;
    s_ps_final_pk = 0;
    s_ps_final_seen_utc = 0;
}

// Parse ISO-8601 UTC timestamp "YYYY-MM-DDTHH:MM:SSZ" -> time_t UTC
static time_t parse_iso_utc(const char* iso) {
    if (!iso || strlen(iso) < 19) return 0;
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (sscanf(iso, "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &s) != 6) return 0;
    int yy = y, mm = mo;
    if (mm <= 2) { yy -= 1; mm += 12; }
    int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    uint32_t yoe = (uint32_t)(yy - era * 400);
    uint32_t doy = (153 * (mm - 3) + 2) / 5 + d - 1;
    uint32_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + (int64_t)doe - 719468;
    return (time_t)(days * 86400LL + h * 3600LL + mi * 60LL + s);
}

// Uppercase + fold Latin-1 UTF-8 accents (e.g. Rodón -> RODON, Domínguez -> DOMINGUEZ)
// so player names render crisply across all font sizes with zero missing-glyph boxes.
static char fold_latin1_u8(uint8_t b2) {
    // Handles U+00C0..U+00FF encoded as 0xC3 0x80..0xBF
    switch (b2) {
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85:
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5: return 'A';
        case 0x87: case 0xA7: return 'C';
        case 0x88: case 0x89: case 0x8A: case 0x8B:
        case 0xA8: case 0xA9: case 0xAA: case 0xAB: return 'E';
        case 0x8C: case 0x8D: case 0x8E: case 0x8F:
        case 0xAC: case 0xAD: case 0xAE: case 0xAF: return 'I';
        case 0x91: case 0xB1: return 'N';
        case 0x92: case 0x93: case 0x94: case 0x95: case 0x96: case 0x98:
        case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6: case 0xB8: return 'O';
        case 0x99: case 0x9A: case 0x9B: case 0x9C:
        case 0xB9: case 0xBA: case 0xBB: case 0xBC: return 'U';
        case 0x9D: case 0xBD: case 0xBF: return 'Y';
        default: return 0;
    }
}

static void str_to_upper(char* dst, size_t dst_sz, const char* src) {
    if (!dst || dst_sz == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0, o = 0;
    while (src[i] && o + 1 < dst_sz) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x80) {
            dst[o++] = (char)toupper(c);
            ++i;
        } else if (c == 0xC3 && src[i + 1]) {
            char folded = fold_latin1_u8((unsigned char)src[i + 1]);
            if (folded) dst[o++] = folded;
            i += 2;
        } else if (c == 0xC2 && ((unsigned char)src[i + 1] == 0xB0 || (unsigned char)src[i + 1] == 0xB7)) {
            // Preserve degree (°) and middle dot (·)
            if (o + 2 < dst_sz) {
                dst[o++] = src[i];
                dst[o++] = src[i + 1];
            }
            i += 2;
        } else if (c == 0xE2 && (unsigned char)src[i + 1] == 0x80 &&
                   ((unsigned char)src[i + 2] == 0x93 || (unsigned char)src[i + 2] == 0x94)) {
            // Preserve en-dash (–) and em-dash (—)
            if (o + 3 < dst_sz) {
                dst[o++] = src[i];
                dst[o++] = src[i + 1];
                dst[o++] = src[i + 2];
            }
            i += 3;
        } else if ((c & 0xE0) == 0xC0 && src[i + 1]) {
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && src[i + 1] && src[i + 2]) {
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && src[i + 1] && src[i + 2] && src[i + 3]) {
            i += 4;
        } else {
            ++i;
        }
    }
    dst[o] = '\0';
}

// Extract uppercase last name from "Aaron Judge" or "Fernando Tatis Jr."
static void extract_last_name(char* dst, size_t dst_sz, const char* full_name) {
    if (!full_name || !full_name[0]) {
        strlcpy(dst, "TBD", dst_sz);
        return;
    }
    const char* last_space = strrchr(full_name, ' ');
    if (!last_space) {
        str_to_upper(dst, dst_sz, full_name);
        return;
    }
    const char* suffix = last_space + 1;
    // Handle Jr., Sr., II, III
    if (strcmp(suffix, "Jr.") == 0 || strcmp(suffix, "Sr.") == 0 ||
        strcmp(suffix, "II") == 0 || strcmp(suffix, "III") == 0) {
        const char* p = last_space - 1;
        while (p > full_name && *p != ' ') --p;
        if (*p == ' ') ++p;
        char tmp[40];
        size_t len = (size_t)(last_space - p);
        if (len >= sizeof(tmp)) len = sizeof(tmp) - 1;
        memcpy(tmp, p, len);
        tmp[len] = '\0';
        str_to_upper(dst, dst_sz, tmp);
        return;
    }
    str_to_upper(dst, dst_sz, suffix);
}

static void format_ordinal(int n, char* dst, size_t sz) {
    const char* suf = "TH";
    int mod100 = n % 100;
    if (mod100 < 11 || mod100 > 13) {
        switch (n % 10) {
            case 1: suf = "ST"; break;
            case 2: suf = "ND"; break;
            case 3: suf = "RD"; break;
            default: break;
        }
    }
    snprintf(dst, sz, "%d%s", n, suf);
}

static void format_short_month_day(time_t utc, char* dst, size_t sz) {
    static const char* kMonths[12] = {"JAN","FEB","MAR","APR","MAY","JUN","JUL","AUG","SEP","OCT","NOV","DEC"};
    struct tm lt = {};
    localtime_r(&utc, &lt);
    snprintf(dst, sz, "%s %d", kMonths[lt.tm_mon % 12], lt.tm_mday);
}

static void format_local_time_12h(time_t utc, char* dst, size_t sz) {
    struct tm lt = {};
    localtime_r(&utc, &lt);
    int hr = lt.tm_hour % 12;
    if (hr == 0) hr = 12;
    snprintf(dst, sz, "%d:%02d %s", hr, lt.tm_min, (lt.tm_hour >= 12) ? "PM" : "AM");
}

static void map_pitch_type(const char* code, const char* desc, char* out_label, size_t sz, uint32_t& out_color) {
    // Fastball #EF4444, Breaking #38BDF8, Offspeed #10B981
    if (!code) code = "";
    if (strcmp(code, "FF") == 0)      { strlcpy(out_label, "4-SEAM", sz);    out_color = 0xEF4444; return; }
    if (strcmp(code, "SI") == 0 || strcmp(code, "FT") == 0) { strlcpy(out_label, "SINKER", sz); out_color = 0xEF4444; return; }
    if (strcmp(code, "FC") == 0)      { strlcpy(out_label, "CUTTER", sz);    out_color = 0xEF4444; return; }
    if (strcmp(code, "FA") == 0)      { strlcpy(out_label, "FASTBALL", sz);  out_color = 0xEF4444; return; }
    if (strcmp(code, "SL") == 0)      { strlcpy(out_label, "SLIDER", sz);    out_color = 0x38BDF8; return; }
    if (strcmp(code, "ST") == 0)      { strlcpy(out_label, "SWEEPER", sz);   out_color = 0x38BDF8; return; }
    if (strcmp(code, "CU") == 0)      { strlcpy(out_label, "CURVEBALL", sz); out_color = 0x38BDF8; return; }
    if (strcmp(code, "KC") == 0)      { strlcpy(out_label, "KNUCKLE CV", sz);out_color = 0x38BDF8; return; }
    if (strcmp(code, "SV") == 0)      { strlcpy(out_label, "SLURVE", sz);    out_color = 0x38BDF8; return; }
    if (strcmp(code, "CH") == 0)      { strlcpy(out_label, "CHANGEUP", sz);  out_color = 0x10B981; return; }
    if (strcmp(code, "FS") == 0)      { strlcpy(out_label, "SPLITTER", sz);  out_color = 0x10B981; return; }
    if (strcmp(code, "FO") == 0)      { strlcpy(out_label, "FORKBALL", sz);  out_color = 0x10B981; return; }
    if (strcmp(code, "KN") == 0)      { strlcpy(out_label, "KNUCKLE", sz);   out_color = 0x10B981; return; }
    if (desc && desc[0]) {
        str_to_upper(out_label, sz, desc);
    } else {
        strlcpy(out_label, "PITCH", sz);
    }
    out_color = 0xFFFFFF;
}

static bool http_get_json(const char* url, JsonDocument& doc, const JsonDocument* filter = nullptr) {
    esp_task_wdt_reset();
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(15);

    HTTPClient http;
    http.setReuse(false);
    http.setConnectTimeout(10000);
    http.setTimeout(15000);
    http.addHeader("Accept-Encoding", "identity");

    if (!http.begin(client, url)) {
        Serial.printf("[MLB] http.begin failed: %s\n", url);
        s_last_http_code = -1;
        IPAddress resolved;
        s_last_err = (WiFi.hostByName("statsapi.mlb.com", resolved) == 1) ? MLB_ERR_API : MLB_ERR_DNS;
        return false;
    }

    int code = http.GET();
    s_last_http_code = code;
    esp_task_wdt_reset();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[MLB] HTTP %d for %s\n", code, url);
        http.end();
        if (code <= 0) {
            IPAddress resolved;
            s_last_err = (WiFi.hostByName("statsapi.mlb.com", resolved) == 1) ? MLB_ERR_API : MLB_ERR_DNS;
        } else {
            s_last_err = MLB_ERR_API;
        }
        return false;
    }

    // Read body into PSRAM buffer for fast, glitch-free parsing
    int content_len = http.getSize();
    size_t cap = (content_len > 0 && content_len < 300000) ? (size_t)content_len + 1 : 98304;
    char* body = (char*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!body) {
        Serial.println("[MLB] ERROR: PSRAM alloc failed for HTTP body");
        http.end();
        return false;
    }

    NetworkClient* stream = http.getStreamPtr();
    size_t total = 0;
    uint32_t last_rx = millis();
    while (http.connected() || stream->available()) {
        esp_task_wdt_reset();
        size_t avail = stream->available();
        if (avail > 0) {
            if (total + avail + 1 > cap) {
                size_t new_cap = cap * 2;
                if (new_cap > 450000) break;
                char* nb = (char*)heap_caps_realloc(body, new_cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
                if (!nb) break;
                body = nb;
                cap = new_cap;
            }
            int n = stream->readBytes(body + total, avail);
            if (n > 0) {
                total += (size_t)n;
                last_rx = millis();
            }
            if (content_len > 0 && (int)total >= content_len) break;
        } else {
            if (millis() - last_rx > 12000) break;
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
    body[total] = '\0';
    http.end();

    DeserializationError err;
    if (filter) {
        err = deserializeJson(doc, body, total, DeserializationOption::Filter(*filter));
    } else {
        err = deserializeJson(doc, body, total);
    }
    heap_caps_free(body);

    if (err) {
        Serial.printf("[MLB] JSON parse error (%s) bytes=%u\n", err.c_str(), (unsigned)total);
        s_last_err = MLB_ERR_API;
        return false;
    }
    s_last_err = MLB_ERR_NONE;
    return true;
}

static void refresh_season_countdowns(uint16_t team_id, time_t now_utc) {
    if (s_cache.team_id == team_id && s_cache.fetched_ms != 0 &&
        (millis() - s_cache.fetched_ms < 6UL * 3600UL * 1000UL)) {
        return;
    }

    struct tm lt = {};
    localtime_r(&now_utc, &lt);
    int year = lt.tm_year + 1900;
    // After October (post-World Series), target next season (e.g. Nov 2026 -> 2027)
    int target_season = (lt.tm_mon >= 10) ? (year + 1) : year;

    s_cache.team_id = team_id;
    s_cache.next_st_utc = 0;
    s_cache.opening_day_utc = 0;
    s_cache.next_st_matchup[0] = '\0';
    s_cache.next_st_date_venue[0] = '\0';
    s_cache.opening_day_matchup[0] = '\0';
    s_cache.opening_day_date_str[0] = '\0';
    s_cache.opening_day_venue[0] = '\0';

    char url[512];

    // 1. Fetch Spring Training (gameType=S) for target_season
    snprintf(url, sizeof(url),
             "https://statsapi.mlb.com/api/v1/schedule?sportId=1&teamId=%u&season=%d&gameType=S"
             "&fields=dates,date,games,gamePk,gameDate,status,abstractGameState,teams,away,home,team,id,name,venue",
             team_id, target_season);

    {
        JsonDocument doc(&s_psram_alloc);
        if (http_get_json(url, doc)) {
            JsonArray dates = doc["dates"].as<JsonArray>();
            for (JsonObject d : dates) {
                for (JsonObject g : d["games"].as<JsonArray>()) {
                    time_t gt = parse_iso_utc(g["gameDate"] | "");
                    if (gt > now_utc) {
                        s_cache.next_st_utc = gt;
                        uint16_t aid = g["teams"]["away"]["team"]["id"] | 0;
                        uint16_t hid = g["teams"]["home"]["team"]["id"] | 0;
                        snprintf(s_cache.next_st_matchup, sizeof(s_cache.next_st_matchup),
                                 "%s @ %s", mlb_team_tricode_by_id(aid), mlb_team_tricode_by_id(hid));
                        char md[16];
                        format_short_month_day(gt, md, sizeof(md));
                        char venue_up[40];
                        str_to_upper(venue_up, sizeof(venue_up), g["venue"]["name"] | "SPRING TRAINING");
                        snprintf(s_cache.next_st_date_venue, sizeof(s_cache.next_st_date_venue),
                                 "%s · %s", md, venue_up);
                        Serial.printf("[MLB] Next %d ST game: %s (%s)\n",
                                      target_season, s_cache.next_st_matchup, s_cache.next_st_date_venue);
                        goto st_done;
                    }
                }
            }
        }
    }
st_done:

    // 2. Fetch Opening Day (gameType=R, bounded Mar 1 - Apr 15 for tiny ~3KB payload!)
    snprintf(url, sizeof(url),
             "https://statsapi.mlb.com/api/v1/schedule?sportId=1&teamId=%u&season=%d&gameType=R"
             "&startDate=%d-03-01&endDate=%d-04-15"
             "&fields=dates,date,games,gamePk,gameDate,teams,away,home,team,id,name,venue",
             team_id, target_season, target_season, target_season);

    {
        JsonDocument doc(&s_psram_alloc);
        if (http_get_json(url, doc)) {
            JsonArray dates = doc["dates"].as<JsonArray>();
            for (JsonObject d : dates) {
                for (JsonObject g : d["games"].as<JsonArray>()) {
                    time_t gt = parse_iso_utc(g["gameDate"] | "");
                    if (gt > 0) {
                        s_cache.opening_day_utc = gt;
                        uint16_t aid = g["teams"]["away"]["team"]["id"] | 0;
                        uint16_t hid = g["teams"]["home"]["team"]["id"] | 0;
                        snprintf(s_cache.opening_day_matchup, sizeof(s_cache.opening_day_matchup),
                                 "%s @ %s", mlb_team_tricode_by_id(aid), mlb_team_tricode_by_id(hid));
                        format_short_month_day(gt, s_cache.opening_day_date_str, sizeof(s_cache.opening_day_date_str));
                        str_to_upper(s_cache.opening_day_venue, sizeof(s_cache.opening_day_venue),
                                     g["venue"]["name"] | "");
                        Serial.printf("[MLB] %d Opening Day: %s · %s (%s)\n",
                                      target_season, s_cache.opening_day_date_str,
                                      s_cache.opening_day_matchup, s_cache.opening_day_venue);
                        goto od_done;
                    }
                }
            }
        }
    }
od_done:
    s_cache.fetched_ms = millis();
}

static void refresh_division_standings(uint16_t team_id, time_t now_utc) {
    if (s_cache.team_id == team_id && s_cache.standings_fetched_ms != 0 &&
        (millis() - s_cache.standings_fetched_ms < 15UL * 60UL * 1000UL)) {
        return;
    }
    const MlbTeamInfo* tracked = mlb_team_by_id(team_id);
    struct tm lt = {};
    localtime_r(&now_utc, &lt);
    int season = lt.tm_year + 1900;

    char url[384];
    snprintf(url, sizeof(url),
             "https://statsapi.mlb.com/api/v1/standings?leagueId=%u&season=%d&standingsTypes=regularSeason"
             "&fields=records,division,id,teamRecords,team,wins,losses,gamesBack,divisionRank,streak,streakCode,records,splitRecords,type",
             tracked->league_id, season);

    JsonDocument doc(&s_psram_alloc);
    if (!http_get_json(url, doc)) return;

    s_cache.standings_count = 0;
    for (JsonObject rec : doc["records"].as<JsonArray>()) {
        if ((uint16_t)(rec["division"]["id"] | 0) != tracked->division_id) continue;
        uint8_t idx = 0;
        for (JsonObject tr : rec["teamRecords"].as<JsonArray>()) {
            if (idx >= 5) break;
            uint16_t tid = tr["team"]["id"] | 0;
            int w = tr["wins"] | 0;
            int l = tr["losses"] | 0;
            const char* gb = tr["gamesBack"] | "-";
            const char* strk = tr["streak"]["streakCode"] | "-";
            char l10[8] = "-";
            for (JsonObject sr : tr["records"]["splitRecords"].as<JsonArray>()) {
                if (strcmp(sr["type"] | "", "lastTen") == 0) {
                    snprintf(l10, sizeof(l10), "%d-%d", (int)(sr["wins"] | 0), (int)(sr["losses"] | 0));
                    break;
                }
            }
            StandingRow& row = s_cache.standings[idx++];
            row.team_id = tid;
            strlcpy(row.tricode, mlb_team_tricode_by_id(tid), sizeof(row.tricode));
            snprintf(row.wl, sizeof(row.wl), "%d-%d", w, l);
            strlcpy(row.gb, gb, sizeof(row.gb));
            strlcpy(row.l10, l10, sizeof(row.l10));
            strlcpy(row.strk, strk, sizeof(row.strk));

            if (tid == team_id) {
                snprintf(s_cache.tracked_wl, sizeof(s_cache.tracked_wl), "%d-%d", w, l);
                strlcpy(s_cache.tracked_streak, strk, sizeof(s_cache.tracked_streak));
                int rank = atoi(tr["divisionRank"] | "1");
                format_ordinal(rank > 0 ? rank : 1, s_cache.tracked_rank_ord, sizeof(s_cache.tracked_rank_ord));
            }
        }
        s_cache.standings_count = idx;
        s_cache.standings_fetched_ms = millis();
        break;
    }
}

static void copy_cached_countdowns(ScorebugSnapshot& out) {
    out.next_st_utc = s_cache.next_st_utc;
    strlcpy(out.next_st_matchup, s_cache.next_st_matchup, sizeof(out.next_st_matchup));
    strlcpy(out.next_st_date_venue, s_cache.next_st_date_venue, sizeof(out.next_st_date_venue));
    out.opening_day_utc = s_cache.opening_day_utc;
    strlcpy(out.opening_day_matchup, s_cache.opening_day_matchup, sizeof(out.opening_day_matchup));
    strlcpy(out.opening_day_date_str, s_cache.opening_day_date_str, sizeof(out.opening_day_date_str));
    strlcpy(out.opening_day_venue, s_cache.opening_day_venue, sizeof(out.opening_day_venue));

    const MlbTeamInfo* tracked = mlb_team_by_id(out.tracked_team_id);
    strlcpy(out.division_name, tracked->div_name, sizeof(out.division_name));
    memcpy(out.standings, s_cache.standings, sizeof(out.standings));
    out.standings_count = s_cache.standings_count;
}

static bool fetch_and_parse_game_feed(uint32_t game_pk, uint16_t team_id,
                                      const char* tv_hint, const char* series_hint,
                                      ScorebugSnapshot& out) {
    static const char* kFields =
        "gamePk,"
        "gameData,game,type,season,datetime,dateTime,officialDate,status,abstractGameState,codedGameState,detailedState,statusCode,reason,"
        "teams,away,home,id,name,abbreviation,record,wins,losses,venue,weather,temp,condition,"
        "probablePitchers,fullName,"
        "liveData,linescore,currentInning,currentInningOrdinal,inningState,inningHalf,isTopInning,scheduledInnings,balls,strikes,outs,"
        "runs,hits,errors,offense,batter,onDeck,inHole,first,second,third,battingOrder,defense,pitcher,"
        "decisions,winner,loser,save,"
        "plays,currentPlay,result,event,eventType,rbi,description,about,atBatIndex,halfInning,inning,isComplete,isScoringPlay,matchup,pitchHand,batSide,code,"
        "reviewDetails,isOverturned,inProgress,"
        "playEvents,index,isPitch,details,call,type,pitchData,startSpeed,hitData,launchSpeed,totalDistance,launchAngle,count,"
        "boxscore,teamStats,players,person,stats,batting,atBats,hits,runs,homeRuns,doubles,triples,baseOnBalls,hitByPitch,leftOnBase,strikeOuts,summary,"
        "pitching,inningsPitched,numberOfPitches,earnedRuns,hitBatsmen,era,saves,seasonStats,avg,pitchers";

    char url[1100];
    snprintf(url, sizeof(url), "https://statsapi.mlb.com/api/v1.1/game/%lu/feed/live?fields=%s",
             (unsigned long)game_pk, kFields);

    JsonDocument doc(&s_psram_alloc);
    if (!http_get_json(url, doc)) return false;

    JsonObject gd = doc["gameData"];
    JsonObject ld = doc["liveData"];
    JsonObject st = gd["status"];
    JsonObject ls = ld["linescore"];

    out.game_pk = game_pk;
    out.tracked_team_id = team_id;
    const char* gtype = gd["game"]["type"] | "R";
    out.is_spring_training = (gtype[0] == 'S');
    out.is_postseason = (gtype[0] == 'F' || gtype[0] == 'D' || gtype[0] == 'L' || gtype[0] == 'W');

    const char* abs_state = st["abstractGameState"] | "Preview";
    const char* coded = st["codedGameState"] | "S";
    const char* status_code = st["statusCode"] | "S";
    const char* detail = st["detailedState"] | "";
    strlcpy(out.status_detail, detail, sizeof(out.status_detail));
    strlcpy(out.status_code, status_code, sizeof(out.status_code));

    out.is_postponed = (coded[0] == 'D' || coded[0] == 'C' ||
                        strcmp(status_code, "DR") == 0 || strcmp(status_code, "CR") == 0 ||
                        strcasestr(detail, "Postponed") != nullptr || strcasestr(detail, "Cancelled") != nullptr);
    out.is_delayed = (strcasestr(detail, "Delay") != nullptr || strcmp(status_code, "PR") == 0 ||
                      strcmp(status_code, "IR") == 0);
    out.is_warmup = (strcmp(status_code, "PW") == 0 || strcasestr(detail, "Warmup") != nullptr);

    out.first_pitch_utc = parse_iso_utc(gd["datetime"]["dateTime"] | "");

    // Teams & records
    out.away_id = gd["teams"]["away"]["id"] | 0;
    out.home_id = gd["teams"]["home"]["id"] | 0;
    strlcpy(out.away_tri, mlb_team_tricode_by_id(out.away_id, gd["teams"]["away"]["abbreviation"] | ""), sizeof(out.away_tri));
    strlcpy(out.home_tri, mlb_team_tricode_by_id(out.home_id, gd["teams"]["home"]["abbreviation"] | ""), sizeof(out.home_tri));
    out.away_accent = mlb_team_accent_by_id(out.away_id);
    out.home_accent = mlb_team_accent_by_id(out.home_id);
    snprintf(out.away_record, sizeof(out.away_record), "%d-%d",
             (int)(gd["teams"]["away"]["record"]["wins"] | 0),
             (int)(gd["teams"]["away"]["record"]["losses"] | 0));
    snprintf(out.home_record, sizeof(out.home_record), "%d-%d",
             (int)(gd["teams"]["home"]["record"]["wins"] | 0),
             (int)(gd["teams"]["home"]["record"]["losses"] | 0));

    // Linescore R/H/E
    out.away_runs   = ls["teams"]["away"]["runs"] | 0;
    out.home_runs   = ls["teams"]["home"]["runs"] | 0;
    out.away_hits   = ls["teams"]["away"]["hits"] | 0;
    out.home_hits   = ls["teams"]["home"]["hits"] | 0;
    out.away_errors = ls["teams"]["away"]["errors"] | 0;
    out.home_errors = ls["teams"]["home"]["errors"] | 0;

    out.inning = ls["currentInning"] | 1;
    out.scheduled_innings = ls["scheduledInnings"] | 9;
    format_ordinal(out.inning > 0 ? out.inning : 1, out.inning_ordinal, sizeof(out.inning_ordinal));
    out.is_top_inning = ls["isTopInning"] | true;
    strlcpy(out.inning_state, ls["inningState"] | (out.is_top_inning ? "Top" : "Bottom"), sizeof(out.inning_state));
    out.balls = ls["balls"] | 0;
    out.strikes = ls["strikes"] | 0;
    out.outs = ls["outs"] | 0;

    JsonObject off = ls["offense"];
    JsonObject def = ls["defense"];
    out.on_first  = !off["first"].isNull();
    out.on_second = !off["second"].isNull();
    out.on_third  = !off["third"].isNull();

    // Determine screen state from abstractGameState + inningState
    if (strcmp(abs_state, "Final") == 0 && !out.is_postponed) {
        out.state = STATE_POSTGAME;
    } else if (strcmp(abs_state, "Live") == 0 && !out.is_warmup) {
        if (strcasecmp(out.inning_state, "Middle") == 0 || strcasecmp(out.inning_state, "End") == 0) {
            out.state = STATE_BETWEEN;
        } else {
            out.state = STATE_LIVE;
        }
    } else {
        out.state = STATE_PREGAME;
    }

    // No-Hitter / Perfect Game detection (6th+ inning once 5 full innings are in the books)
    out.no_hitter_state = 0;
    out.no_hitter_team_id = 0;
    if ((out.state == STATE_LIVE || out.state == STATE_BETWEEN) && out.inning >= 6) {
        auto eval_no_hitter = [&](bool home_pitching) -> uint8_t {
            // Require >= 5 full innings completed for the pitching side
            if (!home_pitching && out.inning == 6 && out.is_top_inning) return 0;
            int opp_hits = home_pitching ? out.away_hits : out.home_hits;
            if (opp_hits != 0) return 0;
            int opp_runs = home_pitching ? out.away_runs : out.home_runs;
            int def_errs = home_pitching ? out.home_errors : out.away_errors;
            JsonObject pit_ts = ld["boxscore"]["teams"][home_pitching ? "home" : "away"]["teamStats"]["pitching"];
            JsonObject bat_ts = ld["boxscore"]["teams"][home_pitching ? "away" : "home"]["teamStats"]["batting"];
            int bb  = pit_ts["baseOnBalls"] | (int)(bat_ts["baseOnBalls"] | 0);
            int hbp = pit_ts["hitBatsmen"]  | (int)(bat_ts["hitByPitch"]  | 0);
            int lob = bat_ts["leftOnBase"]  | 0;
            bool pitching_now = (home_pitching == out.is_top_inning);
            bool runner_on = pitching_now && (out.on_first || out.on_second || out.on_third);
            bool perfect = (opp_runs == 0 && def_errs == 0 && bb == 0 && hbp == 0 && lob == 0 && !runner_on);
            return perfect ? 2 : 1;
        };
        uint8_t home_nh = eval_no_hitter(true);
        uint8_t away_nh = eval_no_hitter(false);
        if (home_nh > away_nh || (home_nh > 0 && home_nh == away_nh && out.is_top_inning)) {
            out.no_hitter_state = home_nh;
            out.no_hitter_team_id = out.home_id;
        } else if (away_nh > 0) {
            out.no_hitter_state = away_nh;
            out.no_hitter_team_id = out.away_id;
        }
    }

    JsonObject box_away = ld["boxscore"]["teams"]["away"]["players"];
    JsonObject box_home = ld["boxscore"]["teams"]["home"]["players"];
    auto find_player = [&](uint32_t pid) -> JsonObject {
        char key[16];
        snprintf(key, sizeof(key), "ID%lu", (unsigned long)pid);
        if (!box_home[key].isNull()) return box_home[key].as<JsonObject>();
        return box_away[key].as<JsonObject>();
    };

    // --- Populate Pre-Game details (dedicated lines: stadium, temp+condition, TV channel) ---
    {
        str_to_upper(out.pre_venue, sizeof(out.pre_venue), gd["venue"]["name"] | "");

        const char* temp = gd["weather"]["temp"] | "";
        const char* cond_raw = gd["weather"]["condition"] | "";
        char cond_up[28] = "";
        if (cond_raw[0]) str_to_upper(cond_up, sizeof(cond_up), cond_raw);

        if (temp[0] && cond_up[0]) {
            snprintf(out.pre_weather, sizeof(out.pre_weather), "%s°F · %s", temp, cond_up);
        } else if (temp[0]) {
            snprintf(out.pre_weather, sizeof(out.pre_weather), "%s°F", temp);
        } else if (cond_up[0]) {
            strlcpy(out.pre_weather, cond_up, sizeof(out.pre_weather));
        } else {
            out.pre_weather[0] = '\0';
        }

        const char* tv = (tv_hint && tv_hint[0]) ? tv_hint : mlb_team_by_id(team_id)->tv_primary;
        if (tv && tv[0]) {
            str_to_upper(out.pre_tv, sizeof(out.pre_tv), tv);
        } else {
            out.pre_tv[0] = '\0';
        }

        if (out.is_postponed) {
            strlcpy(out.series_footer, "POSTPONED", sizeof(out.series_footer));
        } else if (out.is_spring_training) {
            strlcpy(out.series_footer, "SPRING TRAINING", sizeof(out.series_footer));
        } else if (series_hint && series_hint[0]) {
            str_to_upper(out.series_footer, sizeof(out.series_footer), series_hint);
        } else {
            snprintf(out.series_footer, sizeof(out.series_footer), "%s @ %s", out.away_tri, out.home_tri);
        }

        auto fill_probable = [&](const char* side, char* name_dst, size_t nsz, char* stat_dst, size_t ssz) {
            JsonObject pp = gd["probablePitchers"][side];
            uint32_t pid = pp["id"] | 0;
            const char* fn = pp["fullName"] | "";
            if (!fn[0]) {
                strlcpy(name_dst, "TBD", nsz);
                strlcpy(stat_dst, "UNANNOUNCED", ssz);
                return;
            }
            char lname[24];
            extract_last_name(lname, sizeof(lname), fn);
            strlcpy(name_dst, lname, nsz);
            JsonObject pl = find_player(pid);
            if (!pl.isNull()) {
                int w = pl["seasonStats"]["pitching"]["wins"] | 0;
                int l = pl["seasonStats"]["pitching"]["losses"] | 0;
                const char* era = pl["seasonStats"]["pitching"]["era"] | "-.--";
                snprintf(stat_dst, ssz, "%d-%d · %s ERA", w, l, era);
            } else {
                strlcpy(stat_dst, "PROBABLE", ssz);
            }
        };
        fill_probable("away", out.away_prob_name, sizeof(out.away_prob_name), out.away_prob_stats, sizeof(out.away_prob_stats));
        fill_probable("home", out.home_prob_name, sizeof(out.home_prob_name), out.home_prob_stats, sizeof(out.home_prob_stats));
    }

    // --- Populate Live Matchup & Pitch/Hit Strip ---
    JsonObject cp = ld["plays"]["currentPlay"];
    out.play_index = cp["about"]["atBatIndex"] | 0;
    out.play_is_scoring = cp["about"]["isScoringPlay"] | false;
    out.play_is_complete = cp["about"]["isComplete"] | false;
    out.play_rbi = cp["result"]["rbi"] | 0;
    strlcpy(out.last_play_event, cp["result"]["event"] | "", sizeof(out.last_play_event));
    strlcpy(out.play_event_type, cp["result"]["eventType"] | "", sizeof(out.play_event_type));
    strlcpy(out.play_description, cp["result"]["description"] | "", sizeof(out.play_description));

    uint32_t pitcher_id = cp["matchup"]["pitcher"]["id"] | (uint32_t)(def["pitcher"]["id"] | 0);
    const char* pitcher_fn = cp["matchup"]["pitcher"]["fullName"] | (def["pitcher"]["fullName"] | "");
    const char* p_hand_code = cp["matchup"]["pitchHand"]["code"] | "R";
    out.pitcher_id = pitcher_id;
    snprintf(out.pitcher_hand, sizeof(out.pitcher_hand), "%cHP", (p_hand_code[0] == 'L') ? 'L' : 'R');
    extract_last_name(out.pitcher_name, sizeof(out.pitcher_name), pitcher_fn);
    if (pitcher_id) {
        JsonObject pl = find_player(pitcher_id);
        out.pitcher_pitches = pl["stats"]["pitching"]["numberOfPitches"] | 0;
        const char* ip = pl["stats"]["pitching"]["inningsPitched"] | "0.0";
        int k = pl["stats"]["pitching"]["strikeOuts"] | 0;
        out.pitcher_game_k = k;
        strlcpy(out.pitcher_season_era, pl["seasonStats"]["pitching"]["era"] | "-.--", sizeof(out.pitcher_season_era));
        snprintf(out.pitcher_sub, sizeof(out.pitcher_sub), "%s IP · %d K", ip, k);
    }

    uint32_t batter_id = cp["matchup"]["batter"]["id"] | (uint32_t)(off["batter"]["id"] | 0);
    const char* batter_fn = cp["matchup"]["batter"]["fullName"] | (off["batter"]["fullName"] | "");
    out.batter_id = batter_id;
    extract_last_name(out.batter_name, sizeof(out.batter_name), batter_fn);
    if (batter_id) {
        JsonObject pl = find_player(batter_id);
        int h = pl["stats"]["batting"]["hits"] | 0;
        int ab = pl["stats"]["batting"]["atBats"] | 0;
        int hr = pl["stats"]["batting"]["homeRuns"] | 0;
        int rbi = pl["stats"]["batting"]["rbi"] | 0;
        int bb = pl["stats"]["batting"]["baseOnBalls"] | 0;
        if (hr > 0) snprintf(out.batter_today, sizeof(out.batter_today), "%d-%d, %d HR", h, ab, hr);
        else if (rbi > 0) snprintf(out.batter_today, sizeof(out.batter_today), "%d-%d, %d RBI", h, ab, rbi);
        else if (bb > 0) snprintf(out.batter_today, sizeof(out.batter_today), "%d-%d, %d BB", h, ab, bb);
        else snprintf(out.batter_today, sizeof(out.batter_today), "%d-%d", h, ab);

        const char* avg = pl["seasonStats"]["batting"]["avg"] | ".000";
        int s_hr = pl["seasonStats"]["batting"]["homeRuns"] | 0;
        out.batter_season_hr = s_hr;
        snprintf(out.batter_sub, sizeof(out.batter_sub), "%s · %d HR", avg, s_hr);
    }

    // Latest pitch / ball in play / action / review from currentPlay.playEvents
    out.has_statcast_pitch = false;
    out.is_ball_in_play = false;
    out.fallback_play_text[0] = '\0';
    out.last_action_event_type[0] = '\0';
    out.last_action_desc[0] = '\0';
    out.last_pitch_call_code[0] = '\0';
    out.last_play_event_index = -1;
    out.hit_launch_speed = 0.0f;
    out.hit_distance_ft = 0;
    out.hit_launch_angle = 0;
    out.review_in_progress = false;
    out.review_completed = false;
    out.review_overturned = false;

    if (!cp["reviewDetails"].isNull()) {
        bool in_prog = cp["reviewDetails"]["inProgress"] | false;
        out.review_in_progress = in_prog;
        out.review_completed = !in_prog;
        out.review_overturned = cp["reviewDetails"]["isOverturned"] | false;
    }

    JsonArray events = cp["playEvents"].as<JsonArray>();
    if (events.size() > 0) {
        JsonObject tail = events[events.size() - 1];
        out.last_play_event_index = tail["index"] | (int)(events.size() - 1);
    }

    bool found_pitch = false;
    bool found_action = false;
    for (int i = (int)events.size() - 1; i >= 0; --i) {
        JsonObject ev = events[i];

        // Ignore ABS pitch-level challenges (isPitch == true); only track manager play reviews
        if (!out.review_in_progress && !out.review_completed &&
            !(ev["isPitch"] | false) && !ev["reviewDetails"].isNull()) {
            bool in_prog = ev["reviewDetails"]["inProgress"] | false;
            out.review_in_progress = in_prog;
            out.review_completed = !in_prog;
            out.review_overturned = ev["reviewDetails"]["isOverturned"] | false;
        }

        const char* ev_et = ev["details"]["eventType"] | "";
        if (!found_action && ev_et[0] != '\0' &&
            strcmp(ev_et, "no_pitch") != 0 &&
            strcmp(ev_et, "batter_timeout") != 0 &&
            strcmp(ev_et, "pitcher_step_off") != 0 &&
            strcmp(ev_et, "at_bat_start") != 0 &&
            strcmp(ev_et, "batter_turn") != 0 &&
            strcmp(ev_et, "game_advisory") != 0 &&
            strcmp(ev_et, "other_advance") != 0 &&
            strcmp(ev_et, "runner_placed") != 0) {
            strlcpy(out.last_action_event_type, ev_et, sizeof(out.last_action_event_type));
            strlcpy(out.last_action_desc, ev["details"]["description"] | "", sizeof(out.last_action_desc));
            found_action = true;
        }

        if (!found_pitch && (ev["isPitch"] | false)) {
            found_pitch = true;
            strlcpy(out.last_pitch_call_code, ev["details"]["call"]["code"] | "", sizeof(out.last_pitch_call_code));
            float ev_speed = ev["hitData"]["launchSpeed"] | 0.0f;
            float p_speed  = ev["pitchData"]["startSpeed"] | 0.0f;
            out.hit_launch_speed = ev_speed;
            out.hit_distance_ft  = (int)roundf(ev["hitData"]["totalDistance"] | 0.0f);
            out.hit_launch_angle = (int)roundf(ev["hitData"]["launchAngle"] | 0.0f);

            const char* call_desc = ev["details"]["call"]["description"] | (ev["details"]["description"] | "");
            if (ev_speed > 1.0f) {
                out.has_statcast_pitch = true;
                out.is_ball_in_play = true;
                out.speed_mph = ev_speed;
                const char* res_ev = cp["result"]["event"] | call_desc;
                str_to_upper(out.pitch_type, sizeof(out.pitch_type), res_ev);
                out.pitch_color = 0xF59E0B;
            } else if (p_speed > 1.0f) {
                out.has_statcast_pitch = true;
                out.is_ball_in_play = false;
                out.speed_mph = p_speed;
                map_pitch_type(ev["details"]["type"]["code"] | "",
                               ev["details"]["type"]["description"] | "",
                               out.pitch_type, sizeof(out.pitch_type), out.pitch_color);
            } else {
                const char* fb = (cp["result"]["event"] | "")[0] ? (cp["result"]["event"] | "") : call_desc;
                str_to_upper(out.fallback_play_text, sizeof(out.fallback_play_text), fb[0] ? fb : "IN PLAY");
            }
        }
    }
    if (!out.has_statcast_pitch && !out.fallback_play_text[0]) {
        const char* fb = cp["result"]["event"] | (out.is_delayed ? out.status_detail : "READY FOR PITCH");
        str_to_upper(out.fallback_play_text, sizeof(out.fallback_play_text), fb);
    }

    // --- Populate Between Innings (Due Up + Current Pitcher) ---
    {
        bool mid = (strcasecmp(out.inning_state, "Middle") == 0);
        // Middle of inning -> Home team is due up next (Away pitching); End -> Away due up (Home pitching)
        strlcpy(out.due_up_team, mid ? out.home_tri : out.away_tri, sizeof(out.due_up_team));
        out.btw_pitcher_accent = mid ? out.away_accent : out.home_accent;

        JsonObject up = off;
        uint8_t base_slot = up["battingOrder"] | 1;
        const char* keys[3] = {"batter", "onDeck", "inHole"};
        for (int i = 0; i < 3; ++i) {
            out.due_up[i].slot = ((base_slot - 1 + i) % 9) + 1;
            uint32_t pid = up[keys[i]]["id"] | 0;
            const char* fn = up[keys[i]]["fullName"] | "";
            extract_last_name(out.due_up[i].name, sizeof(out.due_up[i].name), fn);
            if (pid) {
                JsonObject pl = find_player(pid);
                int h = pl["stats"]["batting"]["hits"] | 0;
                int ab = pl["stats"]["batting"]["atBats"] | 0;
                int hr = pl["stats"]["batting"]["homeRuns"] | 0;
                int dbl = pl["stats"]["batting"]["doubles"] | 0;
                int bb = pl["stats"]["batting"]["baseOnBalls"] | 0;
                if (hr > 0) snprintf(out.due_up[i].line, sizeof(out.due_up[i].line), "%d-%d, HR", h, ab);
                else if (dbl > 0) snprintf(out.due_up[i].line, sizeof(out.due_up[i].line), "%d-%d, 2B", h, ab);
                else if (bb > 0) snprintf(out.due_up[i].line, sizeof(out.due_up[i].line), "%d-%d, BB", h, ab);
                else snprintf(out.due_up[i].line, sizeof(out.due_up[i].line), "%d-%d", h, ab);

                const char* avg = pl["seasonStats"]["batting"]["avg"] | ".000";
                int s_hr = pl["seasonStats"]["batting"]["homeRuns"] | 0;
                snprintf(out.due_up[i].season, sizeof(out.due_up[i].season), "%s · %d HR", avg, s_hr);
            } else {
                strlcpy(out.due_up[i].line, "0-0", sizeof(out.due_up[i].line));
                out.due_up[i].season[0] = '\0';
            }
        }
        uint32_t np_id = def["pitcher"]["id"] | 0;
        const char* np_fn = def["pitcher"]["fullName"] | "";
        if (np_fn[0]) {
            char np_last[24];
            extract_last_name(np_last, sizeof(np_last), np_fn);
            const char* era = "-.--";
            const char* ip = "";
            int pitches = 0;
            int k = 0;
            const char* hand = "";
            if (np_id) {
                JsonObject pl = find_player(np_id);
                era = pl["seasonStats"]["pitching"]["era"] | "-.--";
                ip = pl["stats"]["pitching"]["inningsPitched"] | "";
                pitches = pl["stats"]["pitching"]["numberOfPitches"] | 0;
                k = pl["stats"]["pitching"]["strikeOuts"] | 0;
                const char* hc = pl["person"]["pitchHand"]["code"] | "";
                if (hc[0] == 'L') hand = "LHP ";
                else if (hc[0] == 'R') hand = "RHP ";
            }
            snprintf(out.btw_pitcher_name, sizeof(out.btw_pitcher_name), "%s%s", hand, np_last);
            if (pitches > 0 && ip[0]) {
                snprintf(out.btw_pitcher_stats, sizeof(out.btw_pitcher_stats),
                         "%s IP · %dP · %d K", ip, pitches, k);
            } else {
                snprintf(out.btw_pitcher_stats, sizeof(out.btw_pitcher_stats), "%s ERA", era);
            }
        } else {
            strlcpy(out.btw_pitcher_name, "TBD", sizeof(out.btw_pitcher_name));
            out.btw_pitcher_stats[0] = '\0';
        }
    }

    // --- Populate Post-Game (Decisions + Top 2 Key Performers for Tracked Team) ---
    if (out.state == STATE_POSTGAME) {
        JsonObject dec = ld["decisions"];
        auto fill_dec = [&](const char* key, bool is_save, char* dst, size_t sz) {
            uint32_t pid = dec[key]["id"] | 0;
            const char* fn = dec[key]["fullName"] | "";
            if (!fn[0]) { dst[0] = '\0'; return; }
            char ln[24];
            extract_last_name(ln, sizeof(ln), fn);
            JsonObject pl = find_player(pid);
            if (!pl.isNull()) {
                if (is_save) {
                    int sv = pl["seasonStats"]["pitching"]["saves"] | 0;
                    snprintf(dst, sz, "%s (%d)", ln, sv);
                } else {
                    int w = pl["seasonStats"]["pitching"]["wins"] | 0;
                    int l = pl["seasonStats"]["pitching"]["losses"] | 0;
                    snprintf(dst, sz, "%s (%d-%d)", ln, w, l);
                }
            } else {
                strlcpy(dst, ln, sz);
            }
        };
        fill_dec("winner", false, out.win_pitcher, sizeof(out.win_pitcher));
        fill_dec("loser",  false, out.loss_pitcher, sizeof(out.loss_pitcher));
        fill_dec("save",   true,  out.save_pitcher, sizeof(out.save_pitcher));

        // Top 2 Key Performers from tracked team's boxscore (best batter + best pitcher, or top 2)
        JsonObject team_box = (out.home_id == team_id) ? box_home : box_away;
        int best_bat_score = -1;
        int best_pit_score = -1;
        KeyPerformer best_bat = {"", "", ""};
        KeyPerformer best_pit = {"", "", ""};

        for (JsonPair kv : team_box) {
            JsonObject pl = kv.value().as<JsonObject>();
            const char* fn = pl["person"]["fullName"] | "";
            if (!fn[0]) continue;

            // Batter score
            int ab = pl["stats"]["batting"]["atBats"] | 0;
            int h  = pl["stats"]["batting"]["hits"] | 0;
            int hr = pl["stats"]["batting"]["homeRuns"] | 0;
            int rbi = pl["stats"]["batting"]["rbi"] | 0;
            int r = pl["stats"]["batting"]["runs"] | 0;
            int bb = pl["stats"]["batting"]["baseOnBalls"] | 0;
            if (ab > 0 || bb > 0) {
                int sc = h * 3 + hr * 8 + rbi * 4 + r * 2 + bb;
                if (sc > best_bat_score) {
                    best_bat_score = sc;
                    extract_last_name(best_bat.name, sizeof(best_bat.name), fn);
                    if (hr > 0) snprintf(best_bat.stat_line, sizeof(best_bat.stat_line), "%d-%d · %d HR · %d RBI", h, ab, hr, rbi);
                    else if (rbi > 0) snprintf(best_bat.stat_line, sizeof(best_bat.stat_line), "%d-%d · %d RBI · %d R", h, ab, rbi, r);
                    else snprintf(best_bat.stat_line, sizeof(best_bat.stat_line), "%d-%d · %d R · %d BB", h, ab, r, bb);
                    const char* avg = pl["seasonStats"]["batting"]["avg"] | ".000";
                    int shr = pl["seasonStats"]["batting"]["homeRuns"] | 0;
                    snprintf(best_bat.sub_line, sizeof(best_bat.sub_line), "%s AVG · %d HR", avg, shr);
                }
            }

            // Pitcher score
            const char* ip_str = pl["stats"]["pitching"]["inningsPitched"] | "";
            if (ip_str[0]) {
                float ip = atof(ip_str);
                int k = pl["stats"]["pitching"]["strikeOuts"] | 0;
                int er = pl["stats"]["pitching"]["earnedRuns"] | 0;
                int np = pl["stats"]["pitching"]["numberOfPitches"] | 0;
                int sc = (int)(ip * 6.0f) + k * 2 - er * 4;
                if (sc > best_pit_score) {
                    best_pit_score = sc;
                    extract_last_name(best_pit.name, sizeof(best_pit.name), fn);
                    snprintf(best_pit.stat_line, sizeof(best_pit.stat_line), "%s IP · %d ER · %d K", ip_str, er, k);
                    const char* era = pl["seasonStats"]["pitching"]["era"] | "-.--";
                    snprintf(best_pit.sub_line, sizeof(best_pit.sub_line), "%dP · %s ERA", np, era);
                }
            }
        }
        out.performers[0] = best_bat;
        out.performers[1] = best_pit;
    }

    return true;
}

static int postseason_round_rank(const char* gt) {
    if (!gt) return 0;
    switch (gt[0]) {
        case 'W': return 4; // World Series
        case 'L': return 3; // League Championship Series (ALCS/NLCS)
        case 'D': return 2; // Division Series (ALDS/NLDS)
        case 'F': return 1; // Wild Card Series
        default:  return 0;
    }
}

// Automatically follows the best active MLB Postseason game when the tracked team has no game today.
// Priority:
//   1. Sticky while Live (finish watching the current game before jumping to an overlapping one)
//   2. Among Live games: Higher round (W>L>D>F) > Same league as tracked team > High-leverage late/close
//   3. Brief Post-Final hold (4m if another game is Live now, 20m if not)
//   4. Next upcoming Postseason Pre-Game (within 3 days)
static bool try_poll_postseason_autofollow(uint16_t team_id, time_t now_utc, const struct tm& lt_now,
                                           const char* d_yest, const char* d_today, const char* d_week,
                                           ScorebugSnapshot& next) {
    // Only query league-wide postseason schedule during MLB postseason window (Sep 25 - Nov 10)
    bool in_october_window = (lt_now.tm_mon == 9) ||
                             (lt_now.tm_mon == 8 && lt_now.tm_mday >= 25) ||
                             (lt_now.tm_mon == 10 && lt_now.tm_mday <= 10);
    if (!in_october_window) return false;

    char url[720];
    snprintf(url, sizeof(url),
             "https://statsapi.mlb.com/api/v1/schedule?sportId=1&gameTypes=F,D,L,W&startDate=%s&endDate=%s"
             "&hydrate=team,venue,probablePitcher,broadcasts(all),seriesStatus,linescore"
             "&fields=dates,date,games,gamePk,gameType,gameDate,seriesGameNumber,gamesInSeries,"
             "seriesStatus,shortDescription,seriesDescription,status,abstractGameState,codedGameState,"
             "teams,away,home,team,id,name,score,broadcasts,type,linescore,currentInning",
             d_yest, d_week);

    JsonDocument pdoc(&s_psram_alloc);
    if (!http_get_json(url, pdoc)) return false;

    const uint16_t tracked_league = mlb_team_by_id(team_id)->league_id;

    uint32_t sticky_live_pk = 0, sticky_final_pk = 0;
    uint32_t best_live_pk = 0;
    int best_live_score = -1;
    uint32_t best_prev_pk = 0;
    time_t best_prev_utc = 0;
    int best_prev_tie = -1;
    uint32_t recent_final_pk = 0;

    char sticky_tv[24] = "", sticky_ser[48] = "";
    char live_tv[24] = "",   live_ser[48] = "";
    char prev_tv[24] = "",   prev_ser[48] = "";
    char fin_tv[24] = "",    fin_ser[48] = "";

    auto get_tv = [&](JsonObject g, char* dst, size_t sz) {
        dst[0] = '\0';
        for (JsonObject b : g["broadcasts"].as<JsonArray>()) {
            if (strcmp(b["type"] | "", "TV") != 0) continue;
            const char* nm = b["name"] | "";
            if (nm[0]) { strlcpy(dst, nm, sz); break; }
        }
    };

    auto get_ser = [&](JsonObject g, char* dst, size_t sz) {
        const char* sdesc = g["seriesDescription"] | "";
        const char* short_d = g["seriesStatus"]["shortDescription"] | "";
        int gn = g["seriesGameNumber"] | 0;
        const char* gt = g["gameType"] | "";
        const char* round_lbl = (gt[0] == 'W') ? "WORLD SERIES" :
                                (gt[0] == 'L') ? "LCS" :
                                (gt[0] == 'D') ? "DS" :
                                (gt[0] == 'F') ? "WILD CARD" : sdesc;
        if (gn > 0 && short_d[0]) {
            snprintf(dst, sz, "%s G%d · %s", round_lbl, gn, short_d);
        } else if (gn > 0) {
            snprintf(dst, sz, "%s GAME %d", round_lbl, gn);
        } else if (short_d[0]) {
            strlcpy(dst, short_d, sz);
        } else {
            strlcpy(dst, round_lbl, sz);
        }
    };

    for (JsonObject d : pdoc["dates"].as<JsonArray>()) {
        const char* date_str = d["date"] | "";
        bool is_today = (strcmp(date_str, d_today) == 0);
        bool is_yest  = (strcmp(date_str, d_yest) == 0);

        for (JsonObject g : d["games"].as<JsonArray>()) {
            uint32_t pk = g["gamePk"] | 0;
            if (!pk) continue;
            const char* abs_st = g["status"]["abstractGameState"] | "";
            const char* coded  = g["status"]["codedGameState"] | "";
            const char* gt     = g["gameType"] | "";
            if (coded[0] == 'C') continue;
            int rrank = postseason_round_rank(gt);
            if (rrank == 0) continue;

            uint16_t aid = g["teams"]["away"]["team"]["id"] | 0;
            uint16_t hid = g["teams"]["home"]["team"]["id"] | 0;
            bool same_lg = (mlb_team_by_id(aid)->league_id == tracked_league ||
                            mlb_team_by_id(hid)->league_id == tracked_league);
            time_t g_utc = parse_iso_utc(g["gameDate"] | "");

            if (strcmp(abs_st, "Live") == 0) {
                if (pk == s_ps_sticky_pk) {
                    sticky_live_pk = pk;
                    get_tv(g, sticky_tv, sizeof(sticky_tv));
                    get_ser(g, sticky_ser, sizeof(sticky_ser));
                }
                int ar = g["teams"]["away"]["score"] | 0;
                int hr = g["teams"]["home"]["score"] | 0;
                int margin = abs(ar - hr);
                int inn = g["linescore"]["currentInning"] | 1;
                int score = rrank * 10000 +
                            (same_lg ? 1000 : 0) +
                            ((inn >= 7 && margin <= 2) ? 500 : 0) +
                            (20 - min(20, margin)) * 10 +
                            min(15, inn);
                if (score > best_live_score) {
                    best_live_score = score;
                    best_live_pk = pk;
                    get_tv(g, live_tv, sizeof(live_tv));
                    get_ser(g, live_ser, sizeof(live_ser));
                }
            } else if (strcmp(abs_st, "Final") == 0) {
                if (pk == s_ps_sticky_pk) {
                    sticky_final_pk = pk;
                    get_tv(g, sticky_tv, sizeof(sticky_tv));
                    get_ser(g, sticky_ser, sizeof(sticky_ser));
                }
                if (is_today || (is_yest && lt_now.tm_hour < 6)) {
                    recent_final_pk = pk;
                    get_tv(g, fin_tv, sizeof(fin_tv));
                    get_ser(g, fin_ser, sizeof(fin_ser));
                }
            } else if (strcmp(abs_st, "Preview") == 0 && g_utc > (now_utc - 3600L) &&
                       (g_utc - now_utc) <= 3L * 86400L) {
                int tie = rrank * 10 + (same_lg ? 1 : 0);
                if (best_prev_pk == 0 || g_utc < best_prev_utc ||
                    (g_utc == best_prev_utc && tie > best_prev_tie)) {
                    best_prev_pk = pk;
                    best_prev_utc = g_utc;
                    best_prev_tie = tie;
                    get_tv(g, prev_tv, sizeof(prev_tv));
                    get_ser(g, prev_ser, sizeof(prev_ser));
                }
            }
        }
    }

    uint32_t chosen_pk = 0;
    const char* c_tv = "";
    const char* c_ser = "";

    if (sticky_live_pk) {
        chosen_pk = sticky_live_pk;
        c_tv = sticky_tv; c_ser = sticky_ser;
    } else if (sticky_final_pk) {
        if (s_ps_final_pk != sticky_final_pk) {
            s_ps_final_pk = sticky_final_pk;
            s_ps_final_seen_utc = now_utc;
        }
        // Hold just-finished game for 4 min if another game is live (lets 3m Win celebration finish),
        // or 20 min if no other postseason game is live right now.
        long hold_sec = best_live_pk ? (4L * 60L) : (20L * 60L);
        if ((now_utc - s_ps_final_seen_utc) < hold_sec) {
            chosen_pk = sticky_final_pk;
            c_tv = sticky_tv; c_ser = sticky_ser;
        } else {
            s_ps_sticky_pk = 0; // Release stickiness and pick up next live/upcoming game
        }
    }

    if (chosen_pk == 0 && best_live_pk) {
        chosen_pk = best_live_pk;
        s_ps_sticky_pk = best_live_pk;
        c_tv = live_tv; c_ser = live_ser;
    } else if (chosen_pk == 0 && best_prev_pk) {
        chosen_pk = best_prev_pk;
        c_tv = prev_tv; c_ser = prev_ser;
    } else if (chosen_pk == 0 && recent_final_pk) {
        chosen_pk = recent_final_pk;
        c_tv = fin_tv; c_ser = fin_ser;
    }

    if (chosen_pk == 0) return false;

    if (!fetch_and_parse_game_feed(chosen_pk, team_id, c_tv, c_ser, next)) {
        return false;
    }
    next.is_postseason = true;
    next.is_neutral_postseason = (next.away_id != team_id && next.home_id != team_id);
    if (next.state == STATE_POSTGAME) {
        str_to_upper(next.tracked_summary, sizeof(next.tracked_summary),
                     c_ser[0] ? c_ser : "MLB POSTSEASON · FINAL");
    }
    Serial.printf("[MLB] Postseason Auto-Follow -> gamePk=%lu (%s @ %s, %s)\n",
                  (unsigned long)chosen_pk, next.away_tri, next.home_tri, screen_state_name(next.state));
    return true;
}

bool mlb_api_poll(uint16_t team_id, bool postseason_auto_follow, ScorebugSnapshot& out) {
    time_t now_utc = time(nullptr);
    if (now_utc < 1735689600L) {
        Serial.println("[MLB] Waiting for valid clock before polling");
        return false;
    }

    static ScorebugSnapshot next;
    memset(&next, 0, sizeof(next));
    next.tracked_team_id = team_id;
    next.last_update_ms = millis();

    // Refresh seasonal countdowns (ST & Opening Day) if stale
    refresh_season_countdowns(team_id, now_utc);

    // Build window: yesterday .. +7 days in local date
    time_t yest_t = now_utc - 86400L;
    time_t week_t = now_utc + 7L * 86400L;
    struct tm lt_now = {}, lt_yest = {}, lt_week = {};
    localtime_r(&now_utc, &lt_now);
    localtime_r(&yest_t, &lt_yest);
    localtime_r(&week_t, &lt_week);

    char d_today[16], d_yest[16], d_week[16];
    strftime(d_today, sizeof(d_today), "%Y-%m-%d", &lt_now);
    strftime(d_yest,  sizeof(d_yest),  "%Y-%m-%d", &lt_yest);
    strftime(d_week,  sizeof(d_week),  "%Y-%m-%d", &lt_week);

    char sched_url[640];
    snprintf(sched_url, sizeof(sched_url),
             "https://statsapi.mlb.com/api/v1/schedule?sportId=1&teamId=%u&startDate=%s&endDate=%s"
             "&hydrate=team,venue,probablePitcher,broadcasts(all),seriesStatus"
             "&fields=dates,date,games,gamePk,gameType,gameDate,officialDate,seriesGameNumber,gamesInSeries,"
             "seriesStatus,shortDescription,status,abstractGameState,codedGameState,detailedState,statusCode,"
             "teams,away,home,team,id,name,probablePitcher,fullName,venue,broadcasts,type",
             team_id, d_yest, d_week);

    JsonDocument sdoc(&s_psram_alloc);
    if (!http_get_json(sched_url, sdoc)) {
        return false;
    }

    // Scan schedule window to pick the active/relevant game (handles doubleheaders & post-game 8h/6AM hold!)
    uint32_t live_pk = 0, today_prev_pk = 0, today_final_pk = 0, yest_final_pk = 0;
    time_t today_prev_utc = 0;
    uint32_t next_upcoming_pk = 0;
    time_t next_upcoming_utc = 0;
    bool next_upcoming_is_st = false;
    uint16_t next_opp_id = 0;
    bool next_tracked_home = true;
    char next_venue[40] = "";
    char next_prob_line[56] = "";
    char chosen_tv[24] = "";
    char chosen_series[48] = "";

    auto extract_tv = [&](JsonObject g, char* dst, size_t sz) {
        dst[0] = '\0';
        const char* pref = mlb_team_by_id(team_id)->tv_primary;
        for (JsonObject b : g["broadcasts"].as<JsonArray>()) {
            if (strcmp(b["type"] | "", "TV") != 0) continue;
            const char* nm = b["name"] | "";
            if (!nm[0]) continue;
            if (!dst[0]) strlcpy(dst, nm, sz);
            if (pref[0] && strcasestr(nm, pref) != nullptr) {
                strlcpy(dst, nm, sz);
                break;
            }
        }
    };

    auto extract_series = [&](JsonObject g, char* dst, size_t sz) {
        int gn = g["seriesGameNumber"] | 0;
        int tot = g["gamesInSeries"] | 0;
        const char* desc = g["seriesStatus"]["shortDescription"] | "";
        if (gn > 0 && tot > 0 && desc[0]) {
            snprintf(dst, sz, "GAME %d OF %d · %s", gn, tot, desc);
        } else if (gn > 0 && tot > 0) {
            snprintf(dst, sz, "GAME %d OF %d", gn, tot);
        } else {
            dst[0] = '\0';
        }
    };

    for (JsonObject d : sdoc["dates"].as<JsonArray>()) {
        const char* date_str = d["date"] | "";
        bool is_today = (strcmp(date_str, d_today) == 0);
        bool is_yest  = (strcmp(date_str, d_yest) == 0);

        for (JsonObject g : d["games"].as<JsonArray>()) {
            uint32_t pk = g["gamePk"] | 0;
            const char* abs_st = g["status"]["abstractGameState"] | "";
            const char* coded = g["status"]["codedGameState"] | "";
            const char* gt = g["gameType"] | "R";
            time_t g_utc = parse_iso_utc(g["gameDate"] | "");
            bool cancelled = (coded[0] == 'C');

            if (strcmp(abs_st, "Live") == 0) {
                live_pk = pk;
                extract_tv(g, chosen_tv, sizeof(chosen_tv));
                extract_series(g, chosen_series, sizeof(chosen_series));
            } else if (is_today && strcmp(abs_st, "Preview") == 0 && today_prev_pk == 0) {
                today_prev_pk = pk;
                today_prev_utc = g_utc;
                extract_tv(g, chosen_tv, sizeof(chosen_tv));
                extract_series(g, chosen_series, sizeof(chosen_series));
            } else if (is_today && strcmp(abs_st, "Final") == 0 && !cancelled) {
                today_final_pk = pk;
            } else if (is_yest && strcmp(abs_st, "Final") == 0 && !cancelled) {
                yest_final_pk = pk;
            }

            if (g_utc > now_utc && next_upcoming_pk == 0 && !cancelled) {
                next_upcoming_pk = pk;
                next_upcoming_utc = g_utc;
                next_upcoming_is_st = (gt[0] == 'S');
                uint16_t aid = g["teams"]["away"]["team"]["id"] | 0;
                uint16_t hid = g["teams"]["home"]["team"]["id"] | 0;
                next_tracked_home = (hid == team_id);
                next_opp_id = next_tracked_home ? aid : hid;
                str_to_upper(next_venue, sizeof(next_venue), g["venue"]["name"] | "");
                const char* ap = g["teams"]["away"]["probablePitcher"]["fullName"] | "";
                const char* hp = g["teams"]["home"]["probablePitcher"]["fullName"] | "";
                if (ap[0] || hp[0]) {
                    char al[20], hl[20];
                    extract_last_name(al, sizeof(al), ap[0] ? ap : "TBD");
                    extract_last_name(hl, sizeof(hl), hp[0] ? hp : "TBD");
                    snprintf(next_prob_line, sizeof(next_prob_line), "%s VS %s", al, hl);
                } else {
                    strlcpy(next_prob_line, next_venue, sizeof(next_prob_line));
                }
            }
        }
    }

    // Decide which game (if any) to render
    uint32_t active_pk = 0;
    if (live_pk) {
        active_pk = live_pk;
    } else if (today_final_pk && today_prev_pk) {
        // Doubleheader: hold Game 1 Final for 20 min before flipping to Game 2 Pre-Game
        // (unless Game 2 is already within 15 min of first pitch).
        if (s_last_final_game_pk != today_final_pk) {
            s_last_final_game_pk = today_final_pk;
            s_last_final_seen_utc = now_utc;
        }
        bool hold_g1 = ((now_utc - s_last_final_seen_utc) < 20L * 60L) &&
                       (today_prev_utc == 0 || (today_prev_utc - now_utc) > 15L * 60L);
        active_pk = hold_g1 ? today_final_pk : today_prev_pk;
    } else if (today_final_pk) {
        active_pk = today_final_pk;
    } else if (today_prev_pk) {
        // Hold yesterday's Final until 6:00 AM local time before showing today's Pre-Game
        if (yest_final_pk && lt_now.tm_hour < 6) {
            active_pk = yest_final_pk;
        } else {
            active_pk = today_prev_pk;
        }
    } else if (yest_final_pk) {
        // Hold yesterday's Final for 8 hours or until 6:00 AM local time
        bool hold_morning = (lt_now.tm_hour < 6);
        bool hold_8h = (s_last_final_game_pk == yest_final_pk && (now_utc - s_last_final_seen_utc) < 8L * 3600L);
        if (hold_morning || hold_8h) {
            active_pk = yest_final_pk;
        }
    }

    if (active_pk != 0) {
        s_ps_sticky_pk = 0; // Tracked team always takes priority over postseason auto-follow
        if (!fetch_and_parse_game_feed(active_pk, team_id, chosen_tv, chosen_series, next)) {
            return false;
        }
        if (next.state == STATE_POSTGAME) {
            if (s_last_final_game_pk != active_pk) {
                s_last_final_game_pk = active_pk;
                s_last_final_seen_utc = now_utc;
            }
            if (next.is_spring_training) {
                int od_days = (s_cache.opening_day_utc > now_utc)
                                  ? (int)((s_cache.opening_day_utc - now_utc + 86399L) / 86400L)
                                  : 0;
                if (od_days > 0) {
                    snprintf(next.tracked_summary, sizeof(next.tracked_summary),
                             "SPRING TRAINING · OPENING DAY IN %d DAYS", od_days);
                } else {
                    strlcpy(next.tracked_summary, "SPRING TRAINING", sizeof(next.tracked_summary));
                }
            } else {
                refresh_division_standings(team_id, now_utc);
                const MlbTeamInfo* tr = mlb_team_by_id(team_id);
                if (s_cache.tracked_wl[0]) {
                    snprintf(next.tracked_summary, sizeof(next.tracked_summary),
                             "%s %s · %s · %s %s",
                             tr->tricode, s_cache.tracked_wl, s_cache.tracked_streak,
                             s_cache.tracked_rank_ord, tr->div_short);
                } else {
                    snprintf(next.tracked_summary, sizeof(next.tracked_summary), "%s FINAL", tr->tricode);
                }
            }
        }
        copy_cached_countdowns(next);
        out = next;
        return true;
    }

    // Tracked team has no active/held game today -> check Postseason Auto-Follow!
    if (postseason_auto_follow &&
        try_poll_postseason_autofollow(team_id, now_utc, lt_now, d_yest, d_today, d_week, next)) {
        copy_cached_countdowns(next);
        out = next;
        return true;
    }

    // No active game today — check if next game is within 7 days (Off-Day) or Off-Season!
    if (next_upcoming_pk != 0 && (next_upcoming_utc - now_utc) <= 7L * 86400L) {
        snprintf(next.next_game_matchup, sizeof(next.next_game_matchup), "%s %s",
                 next_tracked_home ? "VS" : "@", mlb_team_tricode_by_id(next_opp_id));
        char md[16], tm12[16];
        format_short_month_day(next_upcoming_utc, md, sizeof(md));
        format_local_time_12h(next_upcoming_utc, tm12, sizeof(tm12));
        snprintf(next.next_game_datetime, sizeof(next.next_game_datetime), "%s · %s", md, tm12);

        if (next_upcoming_is_st) {
            next.state = STATE_ST_OFFDAY;
            next.is_spring_training = true;
            strlcpy(next.next_game_detail, next_venue, sizeof(next.next_game_detail));
        } else {
            next.state = STATE_OFFDAY;
            refresh_division_standings(team_id, now_utc);
            strlcpy(next.next_game_detail, next_prob_line, sizeof(next.next_game_detail));
            if (s_cache.tracked_wl[0]) {
                snprintf(next.tracked_record_streak, sizeof(next.tracked_record_streak),
                         "%s · %s", s_cache.tracked_wl, s_cache.tracked_streak);
            } else {
                strlcpy(next.tracked_record_streak, "IN SEASON", sizeof(next.tracked_record_streak));
            }
        }
        copy_cached_countdowns(next);
        out = next;
        return true;
    }

    // Otherwise: State 6 — Off-Season Countdown!
    next.state = STATE_OFFSEASON;
    copy_cached_countdowns(next);
    out = next;
    Serial.printf("[MLB] State=OFFSEASON | Next ST=%s (%s) | Opening Day=%s (%s)\n",
                  out.next_st_matchup, out.next_st_date_venue,
                  out.opening_day_date_str, out.opening_day_matchup);
    return true;
}

uint32_t mlb_api_poll_interval_ms(const ScorebugSnapshot& snap) {
    switch (snap.state) {
        case STATE_LIVE:
            return snap.is_delayed ? (45UL * 1000UL) : (10UL * 1000UL); // Back off to 45s during rain delays
        case STATE_BETWEEN:
            return 20UL * 1000UL;        // 20 seconds
        case STATE_PREGAME: {
            time_t now = time(nullptr);
            if (snap.first_pitch_utc > 0 && now > 0 && (snap.first_pitch_utc - now) <= 900L) {
                return 30UL * 1000UL;    // 30 seconds inside 15 mins of first pitch
            }
            return 5UL * 60UL * 1000UL;  // 5 minutes
        }
        case STATE_POSTGAME:
        case STATE_OFFDAY:
        case STATE_ST_OFFDAY:
            return 15UL * 60UL * 1000UL; // 15 minutes
        case STATE_OFFSEASON:
        default:
            return 60UL * 60UL * 1000UL; // 60 minutes
    }
}
