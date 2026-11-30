#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <time.h>

enum DisplayMode : uint8_t {
    MODE_AUTO = 0,
    MODE_PREVIEW_LIVE,
    MODE_PREVIEW_BETWEEN,
    MODE_PREVIEW_PREGAME,
    MODE_PREVIEW_ST_PREGAME,
    MODE_PREVIEW_POSTGAME_WIN,
    MODE_PREVIEW_ST_POSTGAME,
    MODE_PREVIEW_OFFDAY,
    MODE_PREVIEW_ST_OFFDAY,
    MODE_PREVIEW_OFFSEASON,
    MODE_PREVIEW_OFFSEASON_CLOCK,
    MODE_PREVIEW_CYCLE
};

enum ScreenState : uint8_t {
    STATE_BOOT = 0,
    STATE_CAPTIVE_PORTAL,
    STATE_SETUP_TEAM,
    STATE_OTA_UPDATING,
    STATE_LIVE,
    STATE_BETWEEN,
    STATE_PREGAME,
    STATE_POSTGAME,
    STATE_OFFDAY,
    STATE_ST_OFFDAY,
    STATE_OFFSEASON
};

struct DueUpBatter {
    uint8_t slot;
    char name[24];
    char line[20];
    char season[24];
};

struct KeyPerformer {
    char name[28];
    char stat_line[40];
    char sub_line[32];
};

struct StandingRow {
    uint16_t team_id;
    char tricode[6];
    char wl[12];
    char gb[8];
    char l10[8];
    char strk[8];
};

struct ScorebugSnapshot {
    ScreenState state;
    bool is_spring_training;
    bool is_postseason;
    bool is_neutral_postseason;  // True when Postseason Auto-Follow is showing a non-tracked matchup
    bool stale_offline;
    bool is_delayed;
    bool is_postponed;
    bool is_warmup;
    uint8_t no_hitter_state;     // 0=none, 1=No-Hitter (0H thru 6th+), 2=Perfect Game (0 baserunners thru 6th+)
    uint16_t no_hitter_team_id;  // Pitching team ID throwing the no-hitter / perfect game
    bool offseason_clock_enabled;// Mirrors cfg.offseason_clock_enabled for Off-Season Clock vs Countdown view

    uint32_t game_pk;
    uint16_t tracked_team_id;
    char status_detail[36];
    char status_code[8];

    // Away & Home teams
    uint16_t away_id;
    uint16_t home_id;
    char away_tri[6];
    char home_tri[6];
    uint32_t away_accent;
    uint32_t home_accent;
    char away_record[16];
    char home_record[16];
    int away_runs;
    int home_runs;
    int away_hits;
    int home_hits;
    int away_errors;
    int home_errors;

    // Live game situation
    int inning;
    int scheduled_innings;
    char inning_ordinal[8];
    bool is_top_inning;
    char inning_state[12]; // Top, Bottom, Middle, End
    bool on_first;
    bool on_second;
    bool on_third;
    int balls;
    int strikes;
    int outs;

    // Live matchup (State 1)
    uint32_t pitcher_id;
    char pitcher_name[28];
    char pitcher_hand[6];     // "RHP" / "LHP"
    char pitcher_season_era[12];
    int pitcher_pitches;
    int pitcher_game_k;
    char pitcher_sub[32];
    uint32_t batter_id;
    char batter_name[28];
    char batter_today[24];
    char batter_sub[32];
    int batter_season_hr;

    // Live pitch / Statcast bottom strip (State 1)
    bool has_statcast_pitch;
    bool is_ball_in_play;
    float speed_mph;
    char pitch_type[24];
    uint32_t pitch_color;
    char fallback_play_text[48];
    char last_play_event[32];
    char play_event_type[36];        // result.eventType (e.g. "home_run", "strikeout")
    char play_description[96];       // result.description
    char last_action_event_type[36]; // playEvents[].details.eventType (e.g. "stolen_base_2b")
    char last_action_desc[80];       // playEvents[].details.description
    char last_pitch_call_code[4];    // "C" = called strike, "S" = swinging, etc.
    int play_index;                  // about.atBatIndex
    int last_play_event_index;       // playEvents.back().index
    int play_rbi;                    // result.rbi
    bool play_is_scoring;            // about.isScoringPlay
    bool play_is_complete;           // about.isComplete
    float hit_launch_speed;          // hitData.launchSpeed
    int hit_distance_ft;             // hitData.totalDistance
    int hit_launch_angle;            // hitData.launchAngle
    bool review_in_progress;         // reviewDetails.inProgress
    bool review_completed;           // reviewDetails present & !inProgress
    bool review_overturned;          // reviewDetails.isOverturned

    // Between innings (State 2)
    char due_up_team[6];
    DueUpBatter due_up[3];
    char btw_pitcher_name[32];
    char btw_pitcher_stats[36];
    uint32_t btw_pitcher_accent;

    // Pre-game (State 3)
    time_t first_pitch_utc;
    char series_footer[48];
    char pre_venue[40];
    char pre_weather[40];
    char pre_tv[28];
    char away_prob_name[28];
    char away_prob_stats[32];
    char home_prob_name[28];
    char home_prob_stats[32];

    // Post-game (State 4)
    char tracked_summary[64];
    char win_pitcher[36];
    char loss_pitcher[36];
    char save_pitcher[36];
    KeyPerformer performers[2];

    // Off-day & Division Standings (State 5)
    char tracked_record_streak[32];
    char next_game_matchup[32];
    char next_game_datetime[40];
    char next_game_detail[56];
    char division_name[16];
    StandingRow standings[5];
    uint8_t standings_count;

    // Spring Training / Opening Day / Off-Season countdowns (States 3/4/5/6)
    time_t next_st_utc;
    char next_st_matchup[40];
    char next_st_date_venue[60];
    time_t opening_day_utc;
    char opening_day_matchup[40];
    char opening_day_date_str[24];
    char opening_day_venue[44];

    // OTA status
    uint8_t ota_percent;
    char ota_status[48];

    // Boot / setup / remote diagnostics
    char boot_status[64];
    char error_code[16];      // Persistent (>3 min) ERR-WIFI / ERR-DNS / ERR-TIME / ERR-API
    char setup_ip[24];        // LAN IP shown on STATE_SETUP_TEAM
    char setup_mdns[56];      // mDNS hostname shown on STATE_SETUP_TEAM
    uint32_t last_update_ms;
};

const char* display_mode_name(DisplayMode mode);
DisplayMode display_mode_from_name(const char* name);
const char* screen_state_name(ScreenState st);
