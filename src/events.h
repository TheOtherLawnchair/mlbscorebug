#pragma once

#include "scorebug_model.h"
#include <stdint.h>
#include <stdbool.h>

enum ScorebugEventType : uint8_t {
    EVT_NONE = 0,

    // Tier 1 — Full-Screen Kinetic Takeovers (Tracked Team Only)
    EVT_TEAM_WALK_OFF,
    EVT_TEAM_GRAND_SLAM,
    EVT_TEAM_HR,
    EVT_TEAM_RUN,
    EVT_GAME_WIN,
    EVT_TEAM_TRIPLE_PLAY,

    // Tier 2 — Contextual Zone Animations
    EVT_OPP_HR,
    EVT_TEAM_K,
    EVT_TEAM_K_LOOKING,
    EVT_TEAM_DP,
    EVT_TEAM_SB,
    EVT_TEAM_CS_DEF,
    EVT_TEAM_XBH,
    EVT_PITCHING_CHANGE,
    EVT_GAME_LOSS,

    // Tier 3 — Quiet Opponent, Ongoing Play-by-Play & Neutral Micro-Interactions
    EVT_OPP_RUN,
    EVT_OPP_K,
    EVT_OPP_SB,
    EVT_OPP_DP,
    EVT_OPP_CS,
    EVT_PLAY_RESULT,
    EVT_CHALLENGE_REVIEW,
    EVT_INNING_CHANGE
};

struct ScorebugEvent {
    ScorebugEventType type;
    uint8_t priority;
    uint32_t timestamp_ms;

    // Rich contextual payload for AnimationManager (100% team-agnostic)
    uint16_t tracked_team_id;
    uint16_t actor_team_id;      // Team executing the play (tracked or opponent)
    uint32_t accent_override;    // Optional 24-bit hex accent for Tier 3 neutral/rules plays (0 = use actor theme)
    bool tracked_is_home;
    int runs_delta;              // +1, +2, +3, +4
    int away_runs;
    int home_runs;
    char away_tri[6];
    char home_tri[6];
    char kicker[32];             // e.g. "SOLO", "2-RUN", "3-RUN", "BOS HOME RUN", "NOW PITCHING"
    char headline[36];           // e.g. "HOME RUN", "DOUBLE", "TRIPLE", "GRAND SLAM"
    char player_name[32];        // Batter, pitcher, or runner uppercase last name
    char stat_line[64];          // e.g. "114.2 MPH  ·  446 FT  ·  28°" or "HR #39  ·  NYY LEADS 6-2"
    char secondary_line[64];     // e.g. "JUDGE · 2-RUN HOME RUN" / "64-41 · W3" / "RHP WEAVER · 2.65 ERA"
    char target_base[12];        // "2ND", "3RD", "HOME"
    char detail[80];             // Human-readable log summary
    int pitcher_k_total;         // e.g. 9 -> "9 K"
    bool review_in_progress;     // true = UNDER REVIEW, false = resolved
    bool review_overturned;      // true = OVERTURNED, false = CALL STANDS
    bool chain_game_win;         // true when Walk-Off transitions straight into Final
};

// Reset deduplication & first-poll suppression baseline (call on boot, Wi-Fi reconnect, or team change).
void events_reset_baseline();

// Diffs previous vs current ScorebugSnapshot with strict deduplication, first-poll suppression,
// and single-poll priority resolution. Returns true if an actionable event was emitted into `out_evt`.
bool events_process_diff(const ScorebugSnapshot& prev, const ScorebugSnapshot& curr, ScorebugEvent& out_evt);

// Builds a realistic, team-themed mock ScorebugEvent for the Web UI Animation Test Bench & Demo Reel.
// `variant` optionally adjusts sub-variants (e.g. for EVT_TEAM_HR: 1=Solo, 2=2-Run; for EVT_TEAM_XBH: 2=Double, 3=Triple).
ScorebugEvent events_build_mock(ScorebugEventType type, uint16_t team_id,
                                const ScorebugSnapshot& base_snap, int variant = 0);

const ScorebugEvent& events_last();
const char* event_type_name(ScorebugEventType t);
ScorebugEventType event_type_from_name(const char* name);
uint8_t event_priority(ScorebugEventType t);
