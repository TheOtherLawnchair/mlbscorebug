#include "events.h"
#include "mlb_teams.h"
#include <Arduino.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

static ScorebugEvent s_last_event = {};

// Strict deduplication & first-poll suppression state
struct EventDedupeState {
    bool initialized;
    uint32_t game_pk;
    int last_at_bat_index;
    int last_play_event_index;
    int last_home_score;
    int last_away_score;
    ScreenState last_state;
    uint32_t last_pitcher_id;
    bool last_review_in_progress;
    bool last_review_completed;
    char last_emitted_event_type[36];
    char last_emitted_action_type[36];
};

static EventDedupeState s_dedupe = {};

const char* display_mode_name(DisplayMode mode) {
    switch (mode) {
        case MODE_AUTO:                 return "AUTO";
        case MODE_PREVIEW_LIVE:         return "PREVIEW_LIVE";
        case MODE_PREVIEW_BETWEEN:      return "PREVIEW_BETWEEN";
        case MODE_PREVIEW_PREGAME:      return "PREVIEW_PREGAME";
        case MODE_PREVIEW_ST_PREGAME:   return "PREVIEW_ST_PREGAME";
        case MODE_PREVIEW_POSTGAME_WIN: return "PREVIEW_POSTGAME_WIN";
        case MODE_PREVIEW_ST_POSTGAME:  return "PREVIEW_ST_POSTGAME";
        case MODE_PREVIEW_OFFDAY:       return "PREVIEW_OFFDAY";
        case MODE_PREVIEW_ST_OFFDAY:       return "PREVIEW_ST_OFFDAY";
        case MODE_PREVIEW_OFFSEASON:       return "PREVIEW_OFFSEASON";
        case MODE_PREVIEW_OFFSEASON_CLOCK: return "PREVIEW_OFFSEASON_CLOCK";
        case MODE_PREVIEW_CYCLE:           return "PREVIEW_CYCLE";
        default:                           return "AUTO";
    }
}

DisplayMode display_mode_from_name(const char* name) {
    if (!name) return MODE_AUTO;
    if (strcasecmp(name, "AUTO") == 0)                    return MODE_AUTO;
    if (strcasecmp(name, "PREVIEW_LIVE") == 0)            return MODE_PREVIEW_LIVE;
    if (strcasecmp(name, "PREVIEW_BETWEEN") == 0)         return MODE_PREVIEW_BETWEEN;
    if (strcasecmp(name, "PREVIEW_PREGAME") == 0)         return MODE_PREVIEW_PREGAME;
    if (strcasecmp(name, "PREVIEW_ST_PREGAME") == 0)      return MODE_PREVIEW_ST_PREGAME;
    if (strcasecmp(name, "PREVIEW_POSTGAME_WIN") == 0)    return MODE_PREVIEW_POSTGAME_WIN;
    if (strcasecmp(name, "PREVIEW_ST_POSTGAME") == 0)     return MODE_PREVIEW_ST_POSTGAME;
    if (strcasecmp(name, "PREVIEW_OFFDAY") == 0)          return MODE_PREVIEW_OFFDAY;
    if (strcasecmp(name, "PREVIEW_ST_OFFDAY") == 0)       return MODE_PREVIEW_ST_OFFDAY;
    if (strcasecmp(name, "PREVIEW_OFFSEASON") == 0)       return MODE_PREVIEW_OFFSEASON;
    if (strcasecmp(name, "PREVIEW_OFFSEASON_CLOCK") == 0) return MODE_PREVIEW_OFFSEASON_CLOCK;
    if (strcasecmp(name, "PREVIEW_CYCLE") == 0)           return MODE_PREVIEW_CYCLE;
    return MODE_AUTO;
}

const char* screen_state_name(ScreenState st) {
    switch (st) {
        case STATE_BOOT:           return "BOOT";
        case STATE_CAPTIVE_PORTAL: return "CAPTIVE_PORTAL";
        case STATE_SETUP_TEAM:     return "SETUP_TEAM";
        case STATE_OTA_UPDATING:   return "OTA_UPDATING";
        case STATE_LIVE:           return "LIVE";
        case STATE_BETWEEN:        return "BETWEEN";
        case STATE_PREGAME:        return "PREGAME";
        case STATE_POSTGAME:       return "POSTGAME";
        case STATE_OFFDAY:         return "OFFDAY";
        case STATE_ST_OFFDAY:      return "ST_OFFDAY";
        case STATE_OFFSEASON:      return "OFFSEASON";
        default:                   return "UNKNOWN";
    }
}

const char* event_type_name(ScorebugEventType t) {
    switch (t) {
        case EVT_NONE:             return "NONE";
        case EVT_TEAM_WALK_OFF:    return "EVT_TEAM_WALK_OFF";
        case EVT_TEAM_GRAND_SLAM:  return "EVT_TEAM_GRAND_SLAM";
        case EVT_TEAM_HR:          return "EVT_TEAM_HR";
        case EVT_GAME_WIN:         return "EVT_GAME_WIN";
        case EVT_TEAM_TRIPLE_PLAY: return "EVT_TEAM_TRIPLE_PLAY";
        case EVT_TEAM_RUN:         return "EVT_TEAM_RUN";
        case EVT_OPP_HR:           return "EVT_OPP_HR";
        case EVT_TEAM_K:           return "EVT_TEAM_K";
        case EVT_TEAM_K_LOOKING:   return "EVT_TEAM_K_LOOKING";
        case EVT_TEAM_DP:          return "EVT_TEAM_DP";
        case EVT_TEAM_SB:          return "EVT_TEAM_SB";
        case EVT_TEAM_CS_DEF:      return "EVT_TEAM_CS_DEF";
        case EVT_TEAM_XBH:         return "EVT_TEAM_XBH";
        case EVT_PITCHING_CHANGE:  return "EVT_PITCHING_CHANGE";
        case EVT_GAME_LOSS:        return "EVT_GAME_LOSS";
        case EVT_OPP_RUN:          return "EVT_OPP_RUN";
        case EVT_OPP_K:            return "EVT_OPP_K";
        case EVT_OPP_SB:           return "EVT_OPP_SB";
        case EVT_OPP_DP:           return "EVT_OPP_DP";
        case EVT_OPP_CS:           return "EVT_OPP_CS";
        case EVT_PLAY_RESULT:      return "EVT_PLAY_RESULT";
        case EVT_CHALLENGE_REVIEW: return "EVT_CHALLENGE_REVIEW";
        case EVT_INNING_CHANGE:    return "EVT_INNING_CHANGE";
        default:                   return "UNKNOWN";
    }
}

ScorebugEventType event_type_from_name(const char* name) {
    if (!name) return EVT_NONE;
    if (strcasecmp(name, "walk_off") == 0 || strcasecmp(name, "EVT_TEAM_WALK_OFF") == 0)       return EVT_TEAM_WALK_OFF;
    if (strcasecmp(name, "grand_slam") == 0 || strcasecmp(name, "EVT_TEAM_GRAND_SLAM") == 0)   return EVT_TEAM_GRAND_SLAM;
    if (strcasecmp(name, "home_run") == 0 || strcasecmp(name, "hr") == 0 || strcasecmp(name, "EVT_TEAM_HR") == 0) return EVT_TEAM_HR;
    if (strcasecmp(name, "game_win") == 0 || strcasecmp(name, "win") == 0 || strcasecmp(name, "EVT_GAME_WIN") == 0) return EVT_GAME_WIN;
    if (strcasecmp(name, "triple_play") == 0 || strcasecmp(name, "EVT_TEAM_TRIPLE_PLAY") == 0) return EVT_TEAM_TRIPLE_PLAY;
    if (strcasecmp(name, "team_run") == 0 || strcasecmp(name, "run") == 0 || strcasecmp(name, "EVT_TEAM_RUN") == 0) return EVT_TEAM_RUN;
    if (strcasecmp(name, "opp_hr") == 0 || strcasecmp(name, "EVT_OPP_HR") == 0)                return EVT_OPP_HR;
    if (strcasecmp(name, "team_k") == 0 || strcasecmp(name, "k") == 0 || strcasecmp(name, "EVT_TEAM_K") == 0) return EVT_TEAM_K;
    if (strcasecmp(name, "team_k_looking") == 0 || strcasecmp(name, "k_looking") == 0 || strcasecmp(name, "EVT_TEAM_K_LOOKING") == 0) return EVT_TEAM_K_LOOKING;
    if (strcasecmp(name, "team_dp") == 0 || strcasecmp(name, "dp") == 0 || strcasecmp(name, "EVT_TEAM_DP") == 0) return EVT_TEAM_DP;
    if (strcasecmp(name, "team_sb") == 0 || strcasecmp(name, "sb") == 0 || strcasecmp(name, "EVT_TEAM_SB") == 0) return EVT_TEAM_SB;
    if (strcasecmp(name, "team_cs_def") == 0 || strcasecmp(name, "cs_def") == 0 || strcasecmp(name, "EVT_TEAM_CS_DEF") == 0) return EVT_TEAM_CS_DEF;
    if (strcasecmp(name, "team_xbh") == 0 || strcasecmp(name, "xbh") == 0 || strcasecmp(name, "EVT_TEAM_XBH") == 0) return EVT_TEAM_XBH;
    if (strcasecmp(name, "pitching_change") == 0 || strcasecmp(name, "EVT_PITCHING_CHANGE") == 0) return EVT_PITCHING_CHANGE;
    if (strcasecmp(name, "game_loss") == 0 || strcasecmp(name, "loss") == 0 || strcasecmp(name, "EVT_GAME_LOSS") == 0) return EVT_GAME_LOSS;
    if (strcasecmp(name, "opp_run") == 0 || strcasecmp(name, "EVT_OPP_RUN") == 0)              return EVT_OPP_RUN;
    if (strcasecmp(name, "opp_k") == 0 || strcasecmp(name, "EVT_OPP_K") == 0)                  return EVT_OPP_K;
    if (strcasecmp(name, "opp_sb") == 0 || strcasecmp(name, "EVT_OPP_SB") == 0)                return EVT_OPP_SB;
    if (strcasecmp(name, "opp_dp") == 0 || strcasecmp(name, "EVT_OPP_DP") == 0)                return EVT_OPP_DP;
    if (strcasecmp(name, "opp_cs") == 0 || strcasecmp(name, "EVT_OPP_CS") == 0)                return EVT_OPP_CS;
    if (strcasecmp(name, "play_result") == 0 || strcasecmp(name, "play") == 0 || strcasecmp(name, "EVT_PLAY_RESULT") == 0) return EVT_PLAY_RESULT;
    if (strcasecmp(name, "challenge") == 0 || strcasecmp(name, "review") == 0 || strcasecmp(name, "EVT_CHALLENGE_REVIEW") == 0) return EVT_CHALLENGE_REVIEW;
    if (strcasecmp(name, "inning_change") == 0 || strcasecmp(name, "EVT_INNING_CHANGE") == 0)  return EVT_INNING_CHANGE;
    return EVT_NONE;
}

uint8_t event_priority(ScorebugEventType t) {
    switch (t) {
        case EVT_TEAM_WALK_OFF:    return 100;
        case EVT_TEAM_GRAND_SLAM:  return 95;
        case EVT_TEAM_HR:          return 90;
        case EVT_GAME_WIN:         return 85;
        case EVT_GAME_LOSS:        return 80;
        case EVT_TEAM_TRIPLE_PLAY: return 75;
        case EVT_TEAM_RUN:         return 70;
        case EVT_OPP_HR:           return 65;
        case EVT_TEAM_DP:          return 60;
        case EVT_TEAM_SB:          return 55;
        case EVT_TEAM_CS_DEF:      return 50;
        case EVT_TEAM_K_LOOKING:
        case EVT_TEAM_K:           return 45;
        case EVT_TEAM_XBH:         return 40;
        case EVT_OPP_RUN:          return 35;
        case EVT_PITCHING_CHANGE:  return 30;
        case EVT_CHALLENGE_REVIEW: return 25;
        case EVT_PLAY_RESULT:      return 18;
        case EVT_OPP_DP:
        case EVT_OPP_SB:
        case EVT_OPP_CS:
        case EVT_OPP_K:            return 15;
        case EVT_INNING_CHANGE:    return 10;
        default:                   return 0;
    }
}

void events_reset_baseline() {
    memset(&s_dedupe, 0, sizeof(s_dedupe));
    Serial.println("[EVENT] Deduplication baseline reset (first-poll suppression armed)");
}

static bool is_dp_type(const char* et) {
    return (strcmp(et, "grounded_into_double_play") == 0 ||
            strcmp(et, "double_play") == 0 ||
            strcmp(et, "strikeout_double_play") == 0 ||
            strcmp(et, "sac_fly_double_play") == 0 ||
            strcmp(et, "sac_bunt_double_play") == 0 ||
            strcmp(et, "runner_double_play") == 0 ||
            strcmp(et, "cs_double_play") == 0);
}

static bool is_tp_type(const char* et) {
    return (strcmp(et, "triple_play") == 0 ||
            strcmp(et, "grounded_into_triple_play") == 0 ||
            strcmp(et, "strikeout_triple_play") == 0);
}

static bool is_sb_type(const char* et, char* out_base, size_t bsz) {
    if (strcmp(et, "stolen_base_2b") == 0) { strlcpy(out_base, "2ND", bsz); return true; }
    if (strcmp(et, "stolen_base_3b") == 0) { strlcpy(out_base, "3RD", bsz); return true; }
    if (strcmp(et, "stolen_base_home") == 0) { strlcpy(out_base, "HOME", bsz); return true; }
    if (strcmp(et, "stolen_base") == 0) { strlcpy(out_base, "2ND", bsz); return true; }
    return false;
}

static bool is_cs_type(const char* et, char* out_base, size_t bsz) {
    if (strcmp(et, "caught_stealing_2b") == 0 || strcmp(et, "pickoff_caught_stealing_2b") == 0) { strlcpy(out_base, "2ND", bsz); return true; }
    if (strcmp(et, "caught_stealing_3b") == 0 || strcmp(et, "pickoff_caught_stealing_3b") == 0) { strlcpy(out_base, "3RD", bsz); return true; }
    if (strcmp(et, "caught_stealing_home") == 0 || strcmp(et, "pickoff_caught_stealing_home") == 0) { strlcpy(out_base, "HOME", bsz); return true; }
    if (strcmp(et, "caught_stealing") == 0) { strlcpy(out_base, "2ND", bsz); return true; }
    return false;
}

static char fold_latin1_u8_evt(uint8_t b2) {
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

static void str_upper_copy(char* dst, size_t sz, const char* src) {
    if (!dst || sz == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t i = 0, o = 0;
    while (src[i] && o + 1 < sz) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x80) {
            dst[o++] = (char)toupper(c);
            ++i;
        } else if (c == 0xC3 && src[i + 1]) {
            char folded = fold_latin1_u8_evt((unsigned char)src[i + 1]);
            if (folded) dst[o++] = folded;
            i += 2;
        } else if (c == 0xC2 && ((unsigned char)src[i + 1] == 0xB0 || (unsigned char)src[i + 1] == 0xB7)) {
            if (o + 2 < sz) { dst[o++] = src[i]; dst[o++] = src[i + 1]; }
            i += 2;
        } else if (c == 0xE2 && (unsigned char)src[i + 1] == 0x80 &&
                   ((unsigned char)src[i + 2] == 0x93 || (unsigned char)src[i + 2] == 0x94)) {
            if (o + 3 < sz) { dst[o++] = src[i]; dst[o++] = src[i + 1]; dst[o++] = src[i + 2]; }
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

// Map an MLB action eventType code (from playEvents[].details.eventType) to a clean broadcast label
static const char* action_event_label(const char* aet, uint32_t* accent_out = nullptr) {
    if (!aet || !aet[0]) return nullptr;
    if (strcmp(aet, "wild_pitch") == 0)     { if (accent_out) *accent_out = 0xF59E0B; return "WILD PITCH"; }
    if (strcmp(aet, "passed_ball") == 0)    { if (accent_out) *accent_out = 0xF59E0B; return "PASSED BALL"; }
    if (strcmp(aet, "balk") == 0 ||
        strcmp(aet, "forced_balk") == 0)    { if (accent_out) *accent_out = 0xF59E0B; return "BALK"; }
    if (strcmp(aet, "catcher_interf") == 0) { if (accent_out) *accent_out = 0xF59E0B; return "CATCHER INTERFERENCE"; }
    if (strcmp(aet, "stolen_base_home") == 0) { if (accent_out) *accent_out = 0xF59E0B; return "STEAL OF HOME"; }
    if (strcmp(aet, "pickoff_1b") == 0)     { if (accent_out) *accent_out = 0;        return "PICKED OFF · 1ST"; }
    if (strcmp(aet, "pickoff_2b") == 0)     { if (accent_out) *accent_out = 0;        return "PICKED OFF · 2ND"; }
    if (strcmp(aet, "pickoff_3b") == 0)     { if (accent_out) *accent_out = 0;        return "PICKED OFF · 3RD"; }
    if (strcmp(aet, "pickoff_error_1b") == 0) { if (accent_out) *accent_out = 0xF59E0B; return "PICKOFF ERROR · 1ST"; }
    if (strcmp(aet, "pickoff_error_2b") == 0) { if (accent_out) *accent_out = 0xF59E0B; return "PICKOFF ERROR · 2ND"; }
    if (strcmp(aet, "pickoff_error_3b") == 0) { if (accent_out) *accent_out = 0xF59E0B; return "PICKOFF ERROR · 3RD"; }
    if (strcmp(aet, "defensive_indiff") == 0) { if (accent_out) *accent_out = 0x71717A; return "DEF. INDIFFERENCE"; }
    if (strcmp(aet, "mound_visit") == 0)    { if (accent_out) *accent_out = 0x71717A; return "MOUND VISIT"; }
    if (strcmp(aet, "ejection") == 0)       { if (accent_out) *accent_out = 0xEF4444; return "EJECTION"; }
    if (strcmp(aet, "injury") == 0)         { if (accent_out) *accent_out = 0xF59E0B; return "INJURY DELAY"; }
    return nullptr;
}

// Format a clean, baseball-authentic description for non-HR scoring plays (1-run or multi-run!)
// Handles RBI hits/walks/sac flies AND non-RBI plays (wild pitch, passed ball, balk, field error, steal of home).
static void format_scoring_play_label(const ScorebugSnapshot& curr, int delta, char* dst, size_t sz) {
    const char* pet = curr.play_event_type;
    const char* aet = curr.last_action_event_type;

    // 1. Mid-at-bat action scoring play (when at-bat result isn't populated yet)
    if (!curr.last_play_event[0] && aet[0]) {
        const char* act = action_event_label(aet);
        if (act) {
            if (delta > 1) snprintf(dst, sz, "%d RUNS · %s", delta, act);
            else strlcpy(dst, act, sz);
            return;
        }
    }

    // 2. Special non-RBI / clean-phrased play types (never prefix "RBI " onto these!)
    if (strcmp(pet, "sac_fly") == 0) {
        if (delta > 1) snprintf(dst, sz, "%d-RUN SAC FLY", delta);
        else strlcpy(dst, "SAC FLY", sz);
        return;
    }
    if (strcmp(pet, "sac_bunt") == 0) {
        if (delta > 1) snprintf(dst, sz, "%d-RUN SAC BUNT", delta);
        else strlcpy(dst, "SAC BUNT", sz);
        return;
    }
    if (strcmp(pet, "field_error") == 0 || strcmp(pet, "error") == 0) {
        if (delta > 1) snprintf(dst, sz, "%d RUNS · FIELD ERROR", delta);
        else strlcpy(dst, "FIELD ERROR", sz);
        return;
    }
    if (strcmp(pet, "catcher_interf") == 0) {
        strlcpy(dst, "CATCHER INTERFERENCE", sz);
        return;
    }
    if (strcmp(pet, "walk") == 0 || strcmp(pet, "intent_walk") == 0) {
        strlcpy(dst, "BASES-LOADED WALK", sz);
        return;
    }
    if (strcmp(pet, "hit_by_pitch") == 0) {
        strlcpy(dst, "BASES-LOADED HBP", sz);
        return;
    }

    char ev_up[28];
    if (curr.last_play_event[0]) {
        str_upper_copy(ev_up, sizeof(ev_up), curr.last_play_event);
    } else {
        strlcpy(ev_up, "SCORING PLAY", sizeof(ev_up));
    }

    if (delta > 1) {
        snprintf(dst, sz, "%d-RUN %s", delta, ev_up);
    } else if (curr.play_rbi > 0 && strcmp(ev_up, "SCORING PLAY") != 0) {
        snprintf(dst, sz, "RBI %s", ev_up);
    } else {
        strlcpy(dst, ev_up, sz);
    }
}

// Format a compact Tier 3 strip label ("JUDGE · SINGLE" or standalone "CATCHER INTERFERENCE")
static void format_t3_play_label(char* dst, size_t sz, const char* player, const char* play) {
    if (player && player[0] && (strlen(player) + strlen(play) + 3 <= 22)) {
        snprintf(dst, sz, "%s · %s", player, play);
    } else {
        strlcpy(dst, play, sz);
    }
}

static void format_hr_stat_line(const ScorebugSnapshot& curr, bool tracked_is_home, char* dst, size_t sz) {
    if (curr.hit_launch_speed > 1.0f && curr.hit_distance_ft > 50 && curr.hit_launch_angle != 0) {
        snprintf(dst, sz, "%.1f MPH  ·  %d FT  ·  %d°",
                 curr.hit_launch_speed, curr.hit_distance_ft, curr.hit_launch_angle);
    } else if (curr.hit_launch_speed > 1.0f && curr.hit_distance_ft > 50) {
        snprintf(dst, sz, "%.1f MPH  ·  %d FT", curr.hit_launch_speed, curr.hit_distance_ft);
    } else if (curr.hit_launch_speed > 1.0f) {
        snprintf(dst, sz, "%.1f MPH EV  ·  HR #%d", curr.hit_launch_speed, curr.batter_season_hr);
    } else {
        const char* tr = tracked_is_home ? curr.home_tri : curr.away_tri;
        int tr_r = tracked_is_home ? curr.home_runs : curr.away_runs;
        int op_r = tracked_is_home ? curr.away_runs : curr.home_runs;
        const char* verb = (tr_r > op_r) ? "LEADS" : ((tr_r == op_r) ? "TIED" : "TRAILS");
        if (curr.batter_season_hr > 0) {
            snprintf(dst, sz, "HR #%d  ·  %s %s %d-%d", curr.batter_season_hr, tr, verb, tr_r, op_r);
        } else {
            snprintf(dst, sz, "%s %s %d-%d", tr, verb, tr_r, op_r);
        }
    }
}

static void init_event_base(ScorebugEvent& e, ScorebugEventType type, const ScorebugSnapshot& curr,
                            uint16_t effective_team_id = 0) {
    memset(&e, 0, sizeof(e));
    uint16_t tid = effective_team_id ? effective_team_id : curr.tracked_team_id;
    e.type = type;
    e.priority = event_priority(type);
    e.timestamp_ms = millis();
    e.tracked_team_id = tid;
    e.tracked_is_home = (curr.home_id == tid);
    e.away_runs = curr.away_runs;
    e.home_runs = curr.home_runs;
    strlcpy(e.away_tri, curr.away_tri, sizeof(e.away_tri));
    strlcpy(e.home_tri, curr.home_tri, sizeof(e.home_tri));
}

bool events_process_diff(const ScorebugSnapshot& prev, const ScorebugSnapshot& curr, ScorebugEvent& out_evt) {
    memset(&out_evt, 0, sizeof(out_evt));

    // Only track active/finished baseball games
    const bool curr_is_game = (curr.game_pk != 0 &&
                               (curr.state == STATE_LIVE || curr.state == STATE_BETWEEN ||
                                curr.state == STATE_PREGAME || curr.state == STATE_POSTGAME));
    if (!curr_is_game) {
        return false;
    }

    // Boot / first-poll / gamePk-switch suppression: establish baseline without firing animations!
    if (!s_dedupe.initialized || s_dedupe.game_pk != curr.game_pk) {
        s_dedupe.initialized = true;
        s_dedupe.game_pk = curr.game_pk;
        s_dedupe.last_at_bat_index = curr.play_index;
        s_dedupe.last_play_event_index = curr.last_play_event_index;
        s_dedupe.last_home_score = curr.home_runs;
        s_dedupe.last_away_score = curr.away_runs;
        s_dedupe.last_state = curr.state;
        s_dedupe.last_pitcher_id = curr.pitcher_id;
        s_dedupe.last_review_in_progress = curr.review_in_progress;
        s_dedupe.last_review_completed = curr.review_completed;
        strlcpy(s_dedupe.last_emitted_event_type, curr.play_event_type, sizeof(s_dedupe.last_emitted_event_type));
        strlcpy(s_dedupe.last_emitted_action_type, curr.last_action_event_type, sizeof(s_dedupe.last_emitted_action_type));
        Serial.printf("[EVENT] Baseline established for gamePk=%lu (state=%s %d-%d, ab=%d, ev=%d)\n",
                      (unsigned long)curr.game_pk, screen_state_name(curr.state),
                      curr.away_runs, curr.home_runs, curr.play_index, curr.last_play_event_index);
        return false;
    }

    const bool just_went_final = (s_dedupe.last_state != STATE_POSTGAME && curr.state == STATE_POSTGAME);

    // In Neutral Postseason Auto-Follow games (neither team is the configured club),
    // dynamically assign hero theme to the scoring/winning/acting team so big October
    // moments fire Tier 1 takeovers in that club's authentic colors!
    uint16_t effective_team_id = curr.tracked_team_id;
    if (curr.is_neutral_postseason) {
        int h_delta = curr.home_runs - s_dedupe.last_home_score;
        int a_delta = curr.away_runs - s_dedupe.last_away_score;
        if (just_went_final) {
            effective_team_id = (curr.home_runs >= curr.away_runs) ? curr.home_id : curr.away_id;
        } else if (h_delta > 0) {
            effective_team_id = curr.home_id;
        } else if (a_delta > 0) {
            effective_team_id = curr.away_id;
        } else if (is_tp_type(curr.play_event_type)) {
            effective_team_id = curr.is_top_inning ? curr.home_id : curr.away_id;
        } else {
            effective_team_id = curr.is_top_inning ? curr.away_id : curr.home_id;
        }
    }

    // Zero-stack helper to initialize any event with effective_team_id
    auto init_evt = [&](ScorebugEvent& e, ScorebugEventType type) {
        init_event_base(e, type, curr, effective_team_id);
    };

    const bool tracked_is_home = (curr.home_id == effective_team_id);
    const bool tracked_batting = (tracked_is_home == !curr.is_top_inning);
    const bool tracked_fielding = !tracked_batting;

    const int team_runs_prev = tracked_is_home ? s_dedupe.last_home_score : s_dedupe.last_away_score;
    const int team_runs_curr = tracked_is_home ? curr.home_runs : curr.away_runs;
    const int opp_runs_prev  = tracked_is_home ? s_dedupe.last_away_score : s_dedupe.last_home_score;
    const int opp_runs_curr  = tracked_is_home ? curr.away_runs : curr.home_runs;

    const int team_delta = team_runs_curr - team_runs_prev;
    const int opp_delta  = opp_runs_curr - opp_runs_prev;

    const bool new_at_bat = (curr.play_index != s_dedupe.last_at_bat_index);
    const bool new_play_event = new_at_bat || (curr.last_play_event_index != s_dedupe.last_play_event_index);
    const bool play_et_changed = new_at_bat ||
                                 (curr.play_event_type[0] != '\0' &&
                                  strcmp(curr.play_event_type, s_dedupe.last_emitted_event_type) != 0);
    const bool action_et_changed = new_play_event &&
                                   (curr.last_action_event_type[0] != '\0' &&
                                    (new_at_bat || strcmp(curr.last_action_event_type, s_dedupe.last_emitted_action_type) != 0));

    // Candidate resolver: keep only the single highest-priority event in this poll
    ScorebugEvent best = {};
    auto consider = [&](const ScorebugEvent& cand) {
        if (cand.type != EVT_NONE && cand.priority > best.priority) {
            best = cand;
        }
    };

    const char* pet = curr.play_event_type;
    const char* aet = curr.last_action_event_type;
    const uint16_t opp_id = tracked_is_home ? curr.away_id : curr.home_id;
    const char* opp_tri   = tracked_is_home ? curr.away_tri : curr.home_tri;

    // 1. Walk-Off (Home tracked team takes lead in bottom 9th+ and wins / completes play)
    if (tracked_is_home && !curr.is_top_inning && curr.inning >= curr.scheduled_innings &&
        team_delta > 0 && curr.home_runs > curr.away_runs &&
        (just_went_final || curr.play_is_complete)) {
        ScorebugEvent e;
        init_evt(e, EVT_TEAM_WALK_OFF);
        e.actor_team_id = effective_team_id;
        e.runs_delta = team_delta;
        e.chain_game_win = just_went_final;
        strlcpy(e.headline, "WALK-OFF", sizeof(e.headline));
        strlcpy(e.player_name, curr.batter_name, sizeof(e.player_name));
        char ev_up[32];
        str_upper_copy(ev_up, sizeof(ev_up), curr.last_play_event[0] ? curr.last_play_event : "WINNING PLAY");
        if (strcmp(pet, "home_run") == 0) {
            snprintf(e.secondary_line, sizeof(e.secondary_line), "%s · %s HOME RUN",
                     curr.batter_name,
                     team_delta == 4 ? "GRAND SLAM" :
                     (team_delta == 3 ? "3-RUN" : (team_delta == 2 ? "2-RUN" : "SOLO")));
        } else {
            snprintf(e.secondary_line, sizeof(e.secondary_line), "%s · WALK-OFF %s", curr.batter_name, ev_up);
        }
        snprintf(e.stat_line, sizeof(e.stat_line), "%s %d — %d %s",
                 curr.home_tri, curr.home_runs, curr.away_runs, curr.away_tri);
        snprintf(e.detail, sizeof(e.detail), "%s (%s)", e.secondary_line, e.stat_line);
        consider(e);
    }

    // 2. Tracked Team Home Run / Grand Slam
    if (tracked_batting && strcmp(pet, "home_run") == 0 && (play_et_changed || team_delta > 0)) {
        int runs = (team_delta > 0) ? team_delta : (curr.play_rbi > 0 ? curr.play_rbi : 1);
        bool is_slam = (runs >= 4);
        ScorebugEvent e;
        init_evt(e, is_slam ? EVT_TEAM_GRAND_SLAM : EVT_TEAM_HR);
        e.actor_team_id = effective_team_id;
        e.runs_delta = runs;
        strlcpy(e.player_name, curr.batter_name, sizeof(e.player_name));
        if (is_slam) {
            strlcpy(e.kicker, "+4", sizeof(e.kicker));
            strlcpy(e.headline, "GRAND SLAM", sizeof(e.headline));
        } else {
            strlcpy(e.kicker, runs == 3 ? "3-RUN" : (runs == 2 ? "2-RUN" : "SOLO"), sizeof(e.kicker));
            strlcpy(e.headline, "HOME RUN", sizeof(e.headline));
        }
        format_hr_stat_line(curr, tracked_is_home, e.stat_line, sizeof(e.stat_line));
        snprintf(e.detail, sizeof(e.detail), "%s %s (%s)", curr.batter_name, e.headline, e.stat_line);
        consider(e);
    }

    // 3. Game Final (Win / Loss)
    if (just_went_final) {
        bool won = (team_runs_curr > opp_runs_curr);
        ScorebugEvent e;
        init_evt(e, won ? EVT_GAME_WIN : EVT_GAME_LOSS);
        e.actor_team_id = won ? effective_team_id : opp_id;
        const TeamTheme& th = mlb_team_theme_by_id(effective_team_id);
        strlcpy(e.headline, won ? th.win_headline : "FINAL", sizeof(e.headline));
        snprintf(e.stat_line, sizeof(e.stat_line), "%s %d — %d %s",
                 tracked_is_home ? curr.home_tri : curr.away_tri, team_runs_curr,
                 opp_runs_curr, opp_tri);
        strlcpy(e.secondary_line, curr.tracked_summary, sizeof(e.secondary_line));
        snprintf(e.detail, sizeof(e.detail), "%s (%s)", e.headline, e.stat_line);
        consider(e);
    }

    // 4. Tracked Team Defensive Triple Play
    if (tracked_fielding && is_tp_type(pet) && play_et_changed) {
        ScorebugEvent e;
        init_evt(e, EVT_TEAM_TRIPLE_PLAY);
        e.actor_team_id = effective_team_id;
        strlcpy(e.headline, "TRIPLE PLAY", sizeof(e.headline));
        str_upper_copy(e.secondary_line, sizeof(e.secondary_line), curr.play_description[0] ? curr.play_description : "3 OUTS TURNED");
        strlcpy(e.detail, "Tracked team turned a Triple Play", sizeof(e.detail));
        consider(e);
    }

    // 5. Tracked Team Non-HR Run Scored (Tier 1 Full-Screen Takeover, 1 or multiple runs!)
    if (team_delta > 0 && strcmp(pet, "home_run") != 0) {
        ScorebugEvent e;
        init_evt(e, EVT_TEAM_RUN);
        e.actor_team_id = effective_team_id;
        e.runs_delta = team_delta;
        const char* tr_tri = tracked_is_home ? curr.home_tri : curr.away_tri;
        snprintf(e.kicker, sizeof(e.kicker), "%s SCORES", tr_tri);
        strlcpy(e.headline, team_delta > 1 ? "RUNS SCORED" : "RUN SCORED", sizeof(e.headline));
        strlcpy(e.player_name, curr.batter_name, sizeof(e.player_name));
        format_scoring_play_label(curr, team_delta, e.secondary_line, sizeof(e.secondary_line));
        snprintf(e.stat_line, sizeof(e.stat_line), "%s %d — %d %s",
                 tr_tri, team_runs_curr, opp_runs_curr, opp_tri);
        snprintf(e.detail, sizeof(e.detail), "+%d %s (%s)", team_delta, e.secondary_line, e.stat_line);
        consider(e);
    }

    // 6. Opponent Home Run (Deliberately restrained)
    if (!tracked_batting && strcmp(pet, "home_run") == 0 && (play_et_changed || opp_delta > 0)) {
        int runs = (opp_delta > 0) ? opp_delta : (curr.play_rbi > 0 ? curr.play_rbi : 1);
        ScorebugEvent e;
        init_evt(e, EVT_OPP_HR);
        e.actor_team_id = opp_id;
        e.runs_delta = runs;
        snprintf(e.kicker, sizeof(e.kicker), "%s HOME RUN", opp_tri);
        strlcpy(e.player_name, curr.batter_name, sizeof(e.player_name));
        if (curr.hit_distance_ft > 50) {
            snprintf(e.stat_line, sizeof(e.stat_line), "%s · %d FT",
                     runs == 4 ? "GRAND SLAM" : (runs == 3 ? "3-RUN" : (runs == 2 ? "2-RUN" : "SOLO")),
                     curr.hit_distance_ft);
        } else {
            snprintf(e.stat_line, sizeof(e.stat_line), "+%d RUN%s", runs, runs > 1 ? "S" : "");
        }
        snprintf(e.detail, sizeof(e.detail), "%s %s (%s)", e.kicker, e.player_name, e.stat_line);
        consider(e);
    }

    // 7. Double Play (Tracked defense = Tier 2; Opponent defense = Tier 3)
    if (is_dp_type(pet) && play_et_changed) {
        ScorebugEvent e;
        init_evt(e, tracked_fielding ? EVT_TEAM_DP : EVT_OPP_DP);
        e.actor_team_id = tracked_fielding ? effective_team_id : opp_id;
        strlcpy(e.headline, "DOUBLE PLAY", sizeof(e.headline));
        snprintf(e.secondary_line, sizeof(e.secondary_line), "%s TURNS TWO",
                 tracked_fielding ? mlb_team_by_id(effective_team_id)->tricode : opp_tri);
        strlcpy(e.detail, e.secondary_line, sizeof(e.detail));
        consider(e);
    }

    // 8. Stolen Base (from action event or play result)
    {
        char base[12] = "";
        bool sb = (action_et_changed && is_sb_type(aet, base, sizeof(base))) ||
                  (play_et_changed && is_sb_type(pet, base, sizeof(base)));
        if (sb) {
            ScorebugEvent e;
            init_evt(e, tracked_batting ? EVT_TEAM_SB : EVT_OPP_SB);
            e.actor_team_id = tracked_batting ? effective_team_id : opp_id;
            strlcpy(e.headline, "STOLEN BASE", sizeof(e.headline));
            strlcpy(e.target_base, base, sizeof(e.target_base));
            strlcpy(e.player_name, curr.batter_name, sizeof(e.player_name));
            snprintf(e.stat_line, sizeof(e.stat_line), "%s SB · %s",
                     tracked_batting ? mlb_team_by_id(effective_team_id)->tricode : opp_tri, base);
            strlcpy(e.detail, e.stat_line, sizeof(e.detail));
            consider(e);
        }
    }

    // 9. Caught Stealing (Tracked defense = Tier 2 EVT_TEAM_CS_DEF; Opponent defense = Tier 3 EVT_OPP_CS)
    {
        char base[12] = "";
        bool cs = (action_et_changed && is_cs_type(aet, base, sizeof(base))) ||
                  (play_et_changed && is_cs_type(pet, base, sizeof(base)));
        if (cs) {
            ScorebugEvent e;
            init_evt(e, tracked_fielding ? EVT_TEAM_CS_DEF : EVT_OPP_CS);
            e.actor_team_id = tracked_fielding ? effective_team_id : opp_id;
            strlcpy(e.headline, "CAUGHT STEALING", sizeof(e.headline));
            strlcpy(e.target_base, base, sizeof(e.target_base));
            snprintf(e.secondary_line, sizeof(e.secondary_line), "OUT AT %s", base);
            snprintf(e.detail, sizeof(e.detail), "CS %s", e.secondary_line);
            consider(e);
        }
    }

    // 10. Strikeout (Tracked pitching = Tier 2 K / Backwards ꓘ; Opponent pitching = Tier 3)
    if ((strcmp(pet, "strikeout") == 0 || strcmp(pet, "strike_out") == 0 ||
         strcmp(pet, "strikeout_double_play") == 0) && play_et_changed) {
        bool looking = (strcmp(curr.last_pitch_call_code, "C") == 0);
        ScorebugEventType kt = tracked_fielding
                                   ? (looking ? EVT_TEAM_K_LOOKING : EVT_TEAM_K)
                                   : EVT_OPP_K;
        ScorebugEvent e;
        init_evt(e, kt);
        e.actor_team_id = tracked_fielding ? effective_team_id : opp_id;
        strlcpy(e.player_name, curr.pitcher_name, sizeof(e.player_name));
        e.pitcher_k_total = curr.pitcher_game_k;
        if (curr.has_statcast_pitch && curr.speed_mph > 1.0f) {
            snprintf(e.stat_line, sizeof(e.stat_line), "%.1f MPH · %s", curr.speed_mph, curr.pitch_type);
        } else {
            strlcpy(e.stat_line, looking ? "CALLED STRIKE THREE" : "SWINGING STRIKEOUT", sizeof(e.stat_line));
        }
        snprintf(e.secondary_line, sizeof(e.secondary_line), "%d K", curr.pitcher_game_k);
        snprintf(e.detail, sizeof(e.detail), "%s %s (%s)", curr.pitcher_name, looking ? "ꓘ" : "K", e.stat_line);
        consider(e);
    }

    // 11. Non-Scoring Extra-Base Hit (Double / Triple by Tracked Team)
    if (tracked_batting && team_delta <= 0 &&
        (strcmp(pet, "double") == 0 || strcmp(pet, "triple") == 0) && play_et_changed) {
        ScorebugEvent e;
        init_evt(e, EVT_TEAM_XBH);
        e.actor_team_id = effective_team_id;
        strlcpy(e.headline, strcmp(pet, "triple") == 0 ? "TRIPLE" : "DOUBLE", sizeof(e.headline));
        strlcpy(e.player_name, curr.batter_name, sizeof(e.player_name));
        if (curr.hit_launch_speed > 1.0f) {
            snprintf(e.stat_line, sizeof(e.stat_line), "%.1f MPH EV", curr.hit_launch_speed);
        } else {
            strlcpy(e.stat_line, curr.batter_today, sizeof(e.stat_line));
        }
        snprintf(e.detail, sizeof(e.detail), "%s %s (%s)", e.player_name, e.headline, e.stat_line);
        consider(e);
    }

    // 12. Opponent Non-HR Run Scored (Quiet Tier 3 strip, 1 or multiple runs, RBI or wild pitch/error/balk)
    if (opp_delta > 0 && strcmp(pet, "home_run") != 0) {
        ScorebugEvent e;
        init_evt(e, EVT_OPP_RUN);
        e.actor_team_id = opp_id;
        e.runs_delta = opp_delta;
        char play_lbl[36];
        format_scoring_play_label(curr, opp_delta, play_lbl, sizeof(play_lbl));
        snprintf(e.stat_line, sizeof(e.stat_line), "%s SCORES · %s", opp_tri, play_lbl);
        strlcpy(e.detail, e.stat_line, sizeof(e.detail));
        consider(e);
    }

    // 13. Pitching Change (Both Teams — detected by action event OR pitcher_id change mid-game)
    bool pitch_sub = (action_et_changed && strcmp(aet, "pitching_substitution") == 0) ||
                     (curr.state == STATE_LIVE && s_dedupe.last_state == STATE_LIVE &&
                      curr.inning == prev.inning && curr.is_top_inning == prev.is_top_inning &&
                      curr.pitcher_id != 0 && s_dedupe.last_pitcher_id != 0 &&
                      curr.pitcher_id != s_dedupe.last_pitcher_id);
    if (pitch_sub) {
        ScorebugEvent e;
        init_evt(e, EVT_PITCHING_CHANGE);
        e.actor_team_id = curr.is_top_inning ? curr.home_id : curr.away_id;
        strlcpy(e.kicker, "NOW PITCHING", sizeof(e.kicker));
        strlcpy(e.player_name, curr.pitcher_name, sizeof(e.player_name));
        snprintf(e.stat_line, sizeof(e.stat_line), "%s %s · %s ERA",
                 curr.pitcher_hand, curr.pitcher_name,
                 curr.pitcher_season_era[0] ? curr.pitcher_season_era : "-.--");
        strlcpy(e.detail, e.stat_line, sizeof(e.detail));
        consider(e);
    }

    // 14. Challenge / Replay Review
    bool review_started  = curr.review_in_progress && !s_dedupe.last_review_in_progress;
    bool review_resolved = curr.review_completed && !s_dedupe.last_review_completed &&
                           (s_dedupe.last_review_in_progress || new_play_event);
    if (review_started || review_resolved) {
        ScorebugEvent e;
        init_evt(e, EVT_CHALLENGE_REVIEW);
        e.actor_team_id = effective_team_id;
        e.review_in_progress = review_started;
        e.review_overturned = curr.review_overturned;
        strlcpy(e.headline,
                review_started ? "UNDER REVIEW" : (curr.review_overturned ? "OVERTURNED" : "CALL STANDS"),
                sizeof(e.headline));
        strlcpy(e.detail, e.headline, sizeof(e.detail));
        consider(e);
    }

    // 15. Ongoing Game Plays & Actions (Tier 3 Bottom Strip: singles, walks, HBP, groundouts,
    //     flyouts, lineouts, pop outs, sac bunts, errors, catcher's interference, wild pitches,
    //     passed balls, balks, pickoffs, mound visits, ejections — same clean style as EVT_OPP_RUN!)
    {
        const uint16_t bat_team_id = curr.is_top_inning ? curr.away_id : curr.home_id;
        const uint16_t fld_team_id = curr.is_top_inning ? curr.home_id : curr.away_id;
        bool emit_play = false;
        ScorebugEvent e;
        init_evt(e, EVT_PLAY_RESULT);

        if (play_et_changed && pet[0] != '\0') {
            if (strcmp(pet, "single") == 0) {
                e.actor_team_id = bat_team_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "SINGLE");
                emit_play = true;
            } else if (!tracked_batting && strcmp(pet, "double") == 0) {
                e.actor_team_id = bat_team_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "DOUBLE");
                emit_play = true;
            } else if (!tracked_batting && strcmp(pet, "triple") == 0) {
                e.actor_team_id = bat_team_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "TRIPLE");
                emit_play = true;
            } else if (strcmp(pet, "walk") == 0) {
                e.actor_team_id = bat_team_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "WALK");
                emit_play = true;
            } else if (strcmp(pet, "intent_walk") == 0) {
                e.actor_team_id = bat_team_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "INT. WALK");
                emit_play = true;
            } else if (strcmp(pet, "hit_by_pitch") == 0) {
                e.actor_team_id = bat_team_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "HBP");
                emit_play = true;
            } else if (strcmp(pet, "catcher_interf") == 0) {
                e.actor_team_id = bat_team_id;
                e.accent_override = 0xF59E0B;
                strlcpy(e.stat_line, "CATCHER INTERFERENCE", sizeof(e.stat_line));
                emit_play = true;
            } else if (strcmp(pet, "batter_interference") == 0 || strcmp(pet, "runner_interference") == 0 ||
                       strcmp(pet, "fielder_interference") == 0 || strcmp(pet, "fan_interference") == 0) {
                e.actor_team_id = fld_team_id;
                e.accent_override = 0xF59E0B;
                char ev_up[28];
                str_upper_copy(ev_up, sizeof(ev_up), curr.last_play_event[0] ? curr.last_play_event : "INTERFERENCE");
                strlcpy(e.stat_line, ev_up, sizeof(e.stat_line));
                emit_play = true;
            } else if (strcmp(pet, "field_error") == 0 || strcmp(pet, "error") == 0) {
                e.actor_team_id = bat_team_id;
                e.accent_override = 0xF59E0B;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "ERROR");
                emit_play = true;
            } else if (strcmp(pet, "sac_bunt") == 0) {
                e.actor_team_id = bat_team_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "SAC BUNT");
                emit_play = true;
            } else if (strcmp(pet, "sac_fly") == 0) {
                e.actor_team_id = bat_team_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "SAC FLY");
                emit_play = true;
            } else if (strcmp(pet, "field_out") == 0) {
                e.actor_team_id = fld_team_id;
                char ev_up[24];
                str_upper_copy(ev_up, sizeof(ev_up), curr.last_play_event[0] ? curr.last_play_event : "OUT");
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, ev_up);
                emit_play = true;
            } else if (strcmp(pet, "force_out") == 0) {
                e.actor_team_id = fld_team_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), curr.batter_name, "FORCEOUT");
                emit_play = true;
            } else if (strcmp(pet, "fielders_choice") == 0 || strcmp(pet, "fielders_choice_out") == 0) {
                e.actor_team_id = bat_team_id;
                strlcpy(e.stat_line, "FIELDER'S CHOICE", sizeof(e.stat_line));
                emit_play = true;
            } else if (strcmp(pet, "other_out") == 0) {
                e.actor_team_id = fld_team_id;
                strlcpy(e.stat_line, "RUNNER OUT", sizeof(e.stat_line));
                emit_play = true;
            }
        } else if (action_et_changed && aet[0] != '\0') {
            uint32_t act_accent = 0;
            const char* lbl = action_event_label(aet, &act_accent);
            if (lbl) {
                e.actor_team_id = fld_team_id;
                e.accent_override = act_accent;
                strlcpy(e.stat_line, lbl, sizeof(e.stat_line));
                emit_play = true;
            }
        }

        if (emit_play) {
            strlcpy(e.detail, e.stat_line, sizeof(e.detail));
            consider(e);
        }
    }

    // 16. Inning / Half-Inning Transition
    if ((curr.state == STATE_LIVE || curr.state == STATE_BETWEEN) &&
        (s_dedupe.last_state == STATE_LIVE || s_dedupe.last_state == STATE_BETWEEN) &&
        (curr.state != s_dedupe.last_state || curr.inning != prev.inning || curr.is_top_inning != prev.is_top_inning)) {
        ScorebugEvent e;
        init_evt(e, EVT_INNING_CHANGE);
        snprintf(e.detail, sizeof(e.detail), "%s %s", curr.inning_state, curr.inning_ordinal);
        consider(e);
    }

    // Update deduplication state unconditionally for next poll
    s_dedupe.last_at_bat_index = curr.play_index;
    s_dedupe.last_play_event_index = curr.last_play_event_index;
    s_dedupe.last_home_score = curr.home_runs;
    s_dedupe.last_away_score = curr.away_runs;
    s_dedupe.last_state = curr.state;
    if (curr.pitcher_id != 0) s_dedupe.last_pitcher_id = curr.pitcher_id;
    s_dedupe.last_review_in_progress = curr.review_in_progress;
    s_dedupe.last_review_completed = curr.review_completed;
    strlcpy(s_dedupe.last_emitted_event_type, curr.play_event_type, sizeof(s_dedupe.last_emitted_event_type));
    strlcpy(s_dedupe.last_emitted_action_type, curr.last_action_event_type, sizeof(s_dedupe.last_emitted_action_type));

    if (best.type != EVT_NONE) {
        s_last_event = best;
        out_evt = best;
        Serial.printf("[EVENT] %s (prio=%u): %s\n",
                      event_type_name(best.type), best.priority, best.detail);
        return true;
    }
    return false;
}

ScorebugEvent events_build_mock(ScorebugEventType type, uint16_t team_id,
                                const ScorebugSnapshot& base_snap, int variant) {
    const MlbTeamInfo* tr = mlb_team_by_id(team_id);
    const bool is_sfg = (team_id == 137);
    const bool is_nyy = (team_id == 147);
    uint16_t opp_id = is_sfg ? 119 : (is_nyy ? 111 : (tr->league_id == 103 ? 147 : 119));
    if (opp_id == team_id) opp_id = 111;
    const MlbTeamInfo* opp = mlb_team_by_id(opp_id);

    const char* star_bat = is_sfg ? "CHAPMAN" : (is_nyy ? "JUDGE" : "SLUGGER");
    const char* speed_bat = is_sfg ? "LEE" : (is_nyy ? "VOLPE" : "LEADOFF");
    const char* ace_pit  = is_sfg ? "WEBB" : (is_nyy ? "COLE" : "ACE");
    const char* rel_pit  = is_sfg ? "WALKER" : (is_nyy ? "WEAVER" : "CLOSER");
    const char* opp_bat  = is_sfg ? "OHTANI" : (is_nyy ? "DEVERS" : "OPPONENT");

    ScorebugEvent e = {};
    e.type = type;
    e.priority = event_priority(type);
    e.timestamp_ms = millis();
    e.tracked_team_id = team_id;
    e.actor_team_id = team_id;
    e.tracked_is_home = true;
    strlcpy(e.away_tri, base_snap.away_tri[0] ? base_snap.away_tri : opp->tricode, sizeof(e.away_tri));
    strlcpy(e.home_tri, base_snap.home_tri[0] ? base_snap.home_tri : tr->tricode, sizeof(e.home_tri));
    e.away_runs = base_snap.away_runs > 0 ? base_snap.away_runs : 3;
    e.home_runs = base_snap.home_runs > 0 ? base_snap.home_runs : 5;

    switch (type) {
        case EVT_TEAM_WALK_OFF:
            e.runs_delta = 2;
            e.home_runs = e.away_runs + 1;
            strlcpy(e.headline, "WALK-OFF", sizeof(e.headline));
            strlcpy(e.player_name, star_bat, sizeof(e.player_name));
            snprintf(e.secondary_line, sizeof(e.secondary_line), "%s · 2-RUN HOME RUN", star_bat);
            snprintf(e.stat_line, sizeof(e.stat_line), "%s %d — %d %s", e.home_tri, e.home_runs, e.away_runs, e.away_tri);
            e.chain_game_win = false;
            break;

        case EVT_TEAM_GRAND_SLAM:
            e.runs_delta = 4;
            e.home_runs = (base_snap.home_runs > 0 ? base_snap.home_runs : 5) + 4;
            strlcpy(e.kicker, "+4", sizeof(e.kicker));
            strlcpy(e.headline, "GRAND SLAM", sizeof(e.headline));
            strlcpy(e.player_name, star_bat, sizeof(e.player_name));
            strlcpy(e.stat_line, "112.4 MPH  ·  431 FT  ·  28°", sizeof(e.stat_line));
            break;

        case EVT_TEAM_HR: {
            int runs = (variant >= 1 && variant <= 3) ? variant : 1;
            e.runs_delta = runs;
            e.home_runs = (base_snap.home_runs > 0 ? base_snap.home_runs : 5) + runs;
            strlcpy(e.kicker, runs == 3 ? "3-RUN" : (runs == 2 ? "2-RUN" : "SOLO"), sizeof(e.kicker));
            strlcpy(e.headline, "HOME RUN", sizeof(e.headline));
            strlcpy(e.player_name, star_bat, sizeof(e.player_name));
            strlcpy(e.stat_line,
                    runs == 3 ? "115.6 MPH  ·  454 FT  ·  29°"
                              : (runs == 2 ? "114.2 MPH  ·  446 FT  ·  27°"
                                           : "111.8 MPH  ·  422 FT  ·  25°"),
                    sizeof(e.stat_line));
            break;
        }

        case EVT_GAME_WIN:
            strlcpy(e.headline, tr->theme.win_headline, sizeof(e.headline));
            snprintf(e.stat_line, sizeof(e.stat_line), "%s 5 — 2 %s", e.home_tri, e.away_tri);
            strlcpy(e.secondary_line, is_sfg ? "59-46 · W4" : "64-41 · W3", sizeof(e.secondary_line));
            break;

        case EVT_TEAM_TRIPLE_PLAY:
            strlcpy(e.headline, "TRIPLE PLAY", sizeof(e.headline));
            strlcpy(e.secondary_line, "5-4-3 AROUND THE HORN · INNING OVER", sizeof(e.secondary_line));
            break;

        case EVT_TEAM_RUN:
            e.runs_delta = (variant >= 2 && variant <= 4) ? variant : 1;
            e.home_runs = (base_snap.home_runs > 0 ? base_snap.home_runs : 5) + e.runs_delta;
            snprintf(e.kicker, sizeof(e.kicker), "%s SCORES", e.home_tri);
            strlcpy(e.headline, e.runs_delta > 1 ? "RUNS SCORED" : "RUN SCORED", sizeof(e.headline));
            strlcpy(e.player_name, star_bat, sizeof(e.player_name));
            if (e.runs_delta == 3)      strlcpy(e.secondary_line, "3-RUN DOUBLE", sizeof(e.secondary_line));
            else if (e.runs_delta == 2) strlcpy(e.secondary_line, "2-RUN SINGLE", sizeof(e.secondary_line));
            else if (e.runs_delta >= 4) snprintf(e.secondary_line, sizeof(e.secondary_line), "%d-RUN DOUBLE", e.runs_delta);
            else                        strlcpy(e.secondary_line, "RBI DOUBLE", sizeof(e.secondary_line));
            snprintf(e.stat_line, sizeof(e.stat_line), "%s %d — %d %s",
                     e.home_tri, e.home_runs, e.away_runs, e.away_tri);
            break;

        case EVT_OPP_HR:
            e.actor_team_id = opp_id;
            e.runs_delta = 1;
            e.away_runs = (base_snap.away_runs > 0 ? base_snap.away_runs : 3) + 1;
            snprintf(e.kicker, sizeof(e.kicker), "%s HOME RUN", opp->tricode);
            strlcpy(e.player_name, opp_bat, sizeof(e.player_name));
            strlcpy(e.stat_line, "SOLO · 408 FT", sizeof(e.stat_line));
            break;

        case EVT_TEAM_K:
            strlcpy(e.player_name, ace_pit, sizeof(e.player_name));
            e.pitcher_k_total = 9;
            strlcpy(e.stat_line, "99.1 MPH · 4-SEAM", sizeof(e.stat_line));
            strlcpy(e.secondary_line, "9 K", sizeof(e.secondary_line));
            break;

        case EVT_TEAM_K_LOOKING:
            strlcpy(e.player_name, ace_pit, sizeof(e.player_name));
            e.pitcher_k_total = 10;
            strlcpy(e.stat_line, "94.6 MPH · SINKER", sizeof(e.stat_line));
            strlcpy(e.secondary_line, "10 K", sizeof(e.secondary_line));
            break;

        case EVT_TEAM_DP:
            strlcpy(e.headline, "DOUBLE PLAY", sizeof(e.headline));
            strlcpy(e.secondary_line, "6-4-3 · TWO OUTS", sizeof(e.secondary_line));
            break;

        case EVT_TEAM_SB:
            strlcpy(e.headline, "STOLEN BASE", sizeof(e.headline));
            strlcpy(e.player_name, speed_bat, sizeof(e.player_name));
            strlcpy(e.target_base, "2ND", sizeof(e.target_base));
            break;

        case EVT_TEAM_CS_DEF:
            strlcpy(e.headline, "CAUGHT STEALING", sizeof(e.headline));
            strlcpy(e.target_base, "2ND", sizeof(e.target_base));
            strlcpy(e.secondary_line, "OUT AT 2ND", sizeof(e.secondary_line));
            break;

        case EVT_TEAM_XBH:
            strlcpy(e.headline, variant == 3 ? "TRIPLE" : "DOUBLE", sizeof(e.headline));
            strlcpy(e.player_name, star_bat, sizeof(e.player_name));
            strlcpy(e.stat_line, variant == 3 ? "109.8 MPH EV" : "108.4 MPH EV", sizeof(e.stat_line));
            break;

        case EVT_PITCHING_CHANGE:
            strlcpy(e.kicker, "NOW PITCHING", sizeof(e.kicker));
            strlcpy(e.player_name, rel_pit, sizeof(e.player_name));
            snprintf(e.stat_line, sizeof(e.stat_line), "RHP %s · 2.65 ERA", rel_pit);
            break;

        case EVT_GAME_LOSS:
            e.actor_team_id = opp_id;
            strlcpy(e.headline, "FINAL", sizeof(e.headline));
            snprintf(e.stat_line, sizeof(e.stat_line), "%s 5 — 2 %s", opp->tricode, e.home_tri);
            break;

        case EVT_OPP_RUN:
            e.actor_team_id = opp_id;
            e.runs_delta = 1;
            e.away_runs = (base_snap.away_runs > 0 ? base_snap.away_runs : 3) + 1;
            snprintf(e.stat_line, sizeof(e.stat_line), "%s SCORES · RBI SINGLE", opp->tricode);
            break;

        case EVT_OPP_K:
            e.actor_team_id = opp_id;
            snprintf(e.stat_line, sizeof(e.stat_line), "STRIKEOUT · %s", star_bat);
            break;

        case EVT_OPP_SB:
            e.actor_team_id = opp_id;
            snprintf(e.stat_line, sizeof(e.stat_line), "%s SB · 2ND", opp->tricode);
            break;

        case EVT_OPP_DP:
            e.actor_team_id = opp_id;
            snprintf(e.stat_line, sizeof(e.stat_line), "%s DOUBLE PLAY · 6-4-3", opp->tricode);
            break;

        case EVT_OPP_CS:
            e.actor_team_id = opp_id;
            snprintf(e.stat_line, sizeof(e.stat_line), "CAUGHT STEALING · 2ND");
            break;

        case EVT_PLAY_RESULT:
            if (variant == 1) {
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), star_bat, "SINGLE");
            } else if (variant == 2) {
                e.accent_override = 0xF59E0B;
                strlcpy(e.stat_line, "WILD PITCH", sizeof(e.stat_line));
            } else if (variant == 3) {
                e.accent_override = 0xF59E0B;
                strlcpy(e.stat_line, "BALK", sizeof(e.stat_line));
            } else if (variant == 4) {
                e.accent_override = 0xF59E0B;
                strlcpy(e.stat_line, "CATCHER INTERFERENCE", sizeof(e.stat_line));
            } else if (variant == 5) {
                e.actor_team_id = opp_id;
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), star_bat, "FLYOUT");
            } else {
                format_t3_play_label(e.stat_line, sizeof(e.stat_line), opp_bat, "GROUNDOUT");
            }
            break;

        case EVT_CHALLENGE_REVIEW:
            e.review_in_progress = (variant == 0);
            e.review_overturned = (variant == 1);
            strlcpy(e.headline,
                    variant == 0 ? "UNDER REVIEW" : (variant == 1 ? "OVERTURNED" : "CALL STANDS"),
                    sizeof(e.headline));
            break;

        default:
            break;
    }

    snprintf(e.detail, sizeof(e.detail), "MOCK %s (%s)", event_type_name(type), tr->tricode);
    s_last_event = e;
    return e;
}

const ScorebugEvent& events_last() {
    return s_last_event;
}
