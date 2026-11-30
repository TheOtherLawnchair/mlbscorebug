#pragma once

#include <stdint.h>
#include <stddef.h>

// Team-agnostic theme tokens driving all UI bars & Tier 1/2/3 animations.
// Switching team_id immediately re-themes every takeover, headline, and accent.
struct TeamTheme {
    uint32_t accent_primary;  // 4px bar & highlight color on pure #000000
    uint32_t takeover_bg;     // Tier 1 full-screen shutter background
    uint32_t takeover_fg;     // High-contrast primary text on takeover_bg
    uint32_t takeover_sub;    // Secondary telemetry/subtext on takeover_bg
    const char* win_headline; // "{NICKNAME} WIN", e.g. "YANKEES WIN", "GIANTS WIN"
};

struct MlbTeamInfo {
    uint16_t id;
    const char* tricode;      // 3-letter canonical code (NYY, SFG, BOS, LAD, ...)
    const char* name;         // Full name (NEW YORK YANKEES)
    const char* short_name;   // Club nickname (YANKEES)
    uint16_t league_id;       // 103 = AL, 104 = NL
    uint16_t division_id;     // 200 ALW, 201 ALE, 202 ALC, 203 NLW, 204 NLE, 205 NLC
    const char* div_short;    // ALE, ALC, ALW, NLE, NLC, NLW
    const char* div_name;     // AL EAST, NL WEST, ...
    uint32_t accent_hex;      // Alias of theme.accent_primary for backwards compatibility
    const char* tv_primary;   // Primary local TV network hint
    TeamTheme theme;
};

const MlbTeamInfo* mlb_team_by_id(uint16_t team_id);
const MlbTeamInfo* mlb_team_by_index(size_t idx);
size_t mlb_team_count();
uint32_t mlb_team_accent_by_id(uint16_t team_id);
const TeamTheme& mlb_team_theme_by_id(uint16_t team_id);
const char* mlb_team_tricode_by_id(uint16_t team_id, const char* fallback_abbr = nullptr);
