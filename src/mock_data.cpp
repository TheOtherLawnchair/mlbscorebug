#include "mock_data.h"
#include "mlb_teams.h"
#include <Arduino.h>
#include <string.h>
#include <stdio.h>

static const DisplayMode kCycleModes[] = {
    MODE_PREVIEW_LIVE,
    MODE_PREVIEW_BETWEEN,
    MODE_PREVIEW_PREGAME,
    MODE_PREVIEW_ST_PREGAME,
    MODE_PREVIEW_POSTGAME_WIN,
    MODE_PREVIEW_ST_POSTGAME,
    MODE_PREVIEW_OFFDAY,
    MODE_PREVIEW_ST_OFFDAY,
    MODE_PREVIEW_OFFSEASON,
};

DisplayMode mock_cycle_mode_for_step(uint8_t step) {
    return kCycleModes[step % (sizeof(kCycleModes) / sizeof(kCycleModes[0]))];
}

uint8_t mock_cycle_step_count() {
    return (uint8_t)(sizeof(kCycleModes) / sizeof(kCycleModes[0]));
}

static time_t now_or_default() {
    time_t now = time(nullptr);
    if (now < 1735689600L) {
        // Fallback if NTP not yet synced: 2026-11-28 04:00 UTC
        now = 1795838400L;
    }
    return now;
}

static void populate_division_standings(uint16_t team_id, ScorebugSnapshot& out) {
    const MlbTeamInfo* tracked = mlb_team_by_id(team_id);
    strlcpy(out.division_name, tracked->div_name, sizeof(out.division_name));

    if (tracked->division_id == 201) { // AL East
        const StandingRow rows[5] = {
            {147, "NYY", "64-41", "-",    "7-3", "W3"},
            {110, "BAL", "61-44", "3.0",  "6-4", "W1"},
            {111, "BOS", "56-49", "8.0",  "5-5", "L1"},
            {139, "TBR", "52-53", "12.0", "4-6", "L2"},
            {141, "TOR", "49-56", "15.0", "5-5", "W2"},
        };
        memcpy(out.standings, rows, sizeof(rows));
        out.standings_count = 5;
    } else if (tracked->division_id == 203) { // NL West
        const StandingRow rows[5] = {
            {119, "LAD", "63-42", "-",    "7-3", "W2"},
            {137, "SFG", "59-46", "4.0",  "8-2", "W4"},
            {135, "SDP", "57-48", "6.0",  "6-4", "W1"},
            {109, "ARI", "54-51", "9.0",  "5-5", "L1"},
            {115, "COL", "39-66", "24.0", "3-7", "L3"},
        };
        memcpy(out.standings, rows, sizeof(rows));
        out.standings_count = 5;
    } else {
        // Dynamically build all 5 clubs in the tracked team's division
        uint8_t idx = 0;
        const char* wls[5]   = {"62-43", "58-47", "55-50", "51-54", "44-61"};
        const char* gbs[5]   = {"-",     "4.0",   "7.0",   "11.0",  "18.0"};
        const char* l10s[5]  = {"7-3",   "6-4",   "5-5",   "4-6",   "3-7"};
        const char* strks[5] = {"W3",    "W1",    "L1",    "L2",    "L4"};
        for (size_t i = 0; i < mlb_team_count() && idx < 5; ++i) {
            const MlbTeamInfo* t = mlb_team_by_index(i);
            if (t->division_id == tracked->division_id) {
                out.standings[idx].team_id = t->id;
                strlcpy(out.standings[idx].tricode, t->tricode, sizeof(out.standings[idx].tricode));
                strlcpy(out.standings[idx].wl, wls[idx], sizeof(out.standings[idx].wl));
                strlcpy(out.standings[idx].gb, gbs[idx], sizeof(out.standings[idx].gb));
                strlcpy(out.standings[idx].l10, l10s[idx], sizeof(out.standings[idx].l10));
                strlcpy(out.standings[idx].strk, strks[idx], sizeof(out.standings[idx].strk));
                idx++;
            }
        }
        out.standings_count = idx;
    }
}

void mock_build_snapshot(DisplayMode mode, uint16_t team_id, ScorebugSnapshot& out) {
    memset(&out, 0, sizeof(out));
    const time_t now = now_or_default();
    const MlbTeamInfo* tracked = mlb_team_by_id(team_id);
    const bool is_sfg = (team_id == 137);
    const bool is_nyy = (team_id == 147);

    // Pick marquee rival for the configured team
    uint16_t rival_id = is_sfg ? 119 : (is_nyy ? 111 : (tracked->league_id == 103 ? 147 : 119));
    if (rival_id == team_id) rival_id = 111;
    const MlbTeamInfo* rival = mlb_team_by_id(rival_id);

    out.tracked_team_id = team_id;
    out.game_pk = 999001;
    out.scheduled_innings = 9;
    out.last_update_ms = millis();

    // Default Away = rival, Home = tracked team
    out.away_id = rival->id;
    out.home_id = tracked->id;
    strlcpy(out.away_tri, rival->tricode, sizeof(out.away_tri));
    strlcpy(out.home_tri, tracked->tricode, sizeof(out.home_tri));
    out.away_accent = rival->accent_hex;
    out.home_accent = tracked->accent_hex;
    strlcpy(out.away_record, is_sfg ? "63-42" : "56-49", sizeof(out.away_record));
    strlcpy(out.home_record, is_sfg ? "59-46" : "64-41", sizeof(out.home_record));

    // Shared countdown targets (realistic relative offsets for crisp previews)
    out.next_st_utc = now + (83L * 86400L) + (11L * 3600L) + (24L * 60L);
    out.opening_day_utc = now + (18L * 86400L) + (4L * 3600L) + (15L * 60L);
    if (is_sfg) {
        strlcpy(out.next_st_matchup, "ARI @ SFG", sizeof(out.next_st_matchup));
        strlcpy(out.next_st_date_venue, "FEB 19 · SCOTTSDALE STADIUM", sizeof(out.next_st_date_venue));
        strlcpy(out.opening_day_matchup, "COL @ SFG", sizeof(out.opening_day_matchup));
        strlcpy(out.opening_day_date_str, "MAR 25", sizeof(out.opening_day_date_str));
        strlcpy(out.opening_day_venue, "ORACLE PARK", sizeof(out.opening_day_venue));
    } else if (is_nyy) {
        strlcpy(out.next_st_matchup, "NYY @ TOR", sizeof(out.next_st_matchup));
        strlcpy(out.next_st_date_venue, "FEB 19 · TD BALLPARK", sizeof(out.next_st_date_venue));
        strlcpy(out.opening_day_matchup, "TOR @ NYY", sizeof(out.opening_day_matchup));
        strlcpy(out.opening_day_date_str, "MAR 25", sizeof(out.opening_day_date_str));
        strlcpy(out.opening_day_venue, "YANKEE STADIUM", sizeof(out.opening_day_venue));
    } else {
        snprintf(out.next_st_matchup, sizeof(out.next_st_matchup), "%s @ %s", tracked->tricode, rival->tricode);
        strlcpy(out.next_st_date_venue, "FEB 19 · SPRING TRAINING", sizeof(out.next_st_date_venue));
        snprintf(out.opening_day_matchup, sizeof(out.opening_day_matchup), "%s @ %s", rival->tricode, tracked->tricode);
        strlcpy(out.opening_day_date_str, "MAR 25", sizeof(out.opening_day_date_str));
        strlcpy(out.opening_day_venue, "HOME BALLPARK", sizeof(out.opening_day_venue));
    }

    switch (mode) {
        case MODE_PREVIEW_LIVE: {
            out.state = STATE_LIVE;
            strlcpy(out.status_detail, "In Progress", sizeof(out.status_detail));
            out.away_runs = is_sfg ? 2 : 3;
            out.home_runs = is_sfg ? 4 : 5;
            out.away_hits = 6;  out.away_errors = 1;
            out.home_hits = 9;  out.home_errors = 0;
            out.inning = 7;
            strlcpy(out.inning_ordinal, "7TH", sizeof(out.inning_ordinal));
            out.is_top_inning = false;
            strlcpy(out.inning_state, "Bottom", sizeof(out.inning_state));
            out.on_first = true;
            out.on_second = false;
            out.on_third = true;
            out.balls = 3;
            out.strikes = 2;
            out.outs = 1;
            if (is_sfg) {
                strlcpy(out.pitcher_name, "YAMAMOTO", sizeof(out.pitcher_name));
                out.pitcher_pitches = 84;
                strlcpy(out.pitcher_sub, "6.1 IP · 7 K", sizeof(out.pitcher_sub));
                strlcpy(out.batter_name, "CHAPMAN", sizeof(out.batter_name));
                strlcpy(out.batter_today, "2-3, HR", sizeof(out.batter_today));
                strlcpy(out.batter_sub, ".274 · 28 HR", sizeof(out.batter_sub));
                out.has_statcast_pitch = true;
                out.speed_mph = 97.4f;
                strlcpy(out.pitch_type, "4-SEAM", sizeof(out.pitch_type));
                out.pitch_color = 0xEF4444;
            } else {
                strlcpy(out.pitcher_name, "CROCHET", sizeof(out.pitcher_name));
                out.pitcher_pitches = 88;
                strlcpy(out.pitcher_sub, "6.1 IP · 8 K", sizeof(out.pitcher_sub));
                strlcpy(out.batter_name, "JUDGE", sizeof(out.batter_name));
                strlcpy(out.batter_today, "2-3, HR", sizeof(out.batter_today));
                strlcpy(out.batter_sub, ".318 · 42 HR", sizeof(out.batter_sub));
                out.has_statcast_pitch = true;
                out.speed_mph = 98.2f;
                strlcpy(out.pitch_type, "4-SEAM", sizeof(out.pitch_type));
                out.pitch_color = 0xEF4444;
            }
            break;
        }

        case MODE_PREVIEW_BETWEEN: {
            out.state = STATE_BETWEEN;
            out.away_runs = is_sfg ? 2 : 3;
            out.home_runs = is_sfg ? 4 : 5;
            out.away_hits = 5; out.away_errors = 1;
            out.home_hits = 8; out.home_errors = 0;
            out.inning = 7;
            strlcpy(out.inning_ordinal, "7TH", sizeof(out.inning_ordinal));
            out.is_top_inning = true;
            strlcpy(out.inning_state, "Middle", sizeof(out.inning_state));
            strlcpy(out.due_up_team, tracked->tricode, sizeof(out.due_up_team));
            out.btw_pitcher_accent = out.away_accent;
            if (is_sfg) {
                out.due_up[0] = {3, "LEE",     "2-3, 2B", ".291 · 14 HR"};
                out.due_up[1] = {4, "CHAPMAN", "1-3, HR", ".274 · 28 HR"};
                out.due_up[2] = {5, "RAMOS",   "1-2, BB", ".268 · 24 HR"};
                strlcpy(out.btw_pitcher_name, "RHP TREINEN", sizeof(out.btw_pitcher_name));
                strlcpy(out.btw_pitcher_stats, "1.0 IP · 14P · 2 K", sizeof(out.btw_pitcher_stats));
            } else {
                out.due_up[0] = {2, "JUDGE",      "2-3, HR", ".318 · 42 HR"};
                out.due_up[1] = {3, "BELLINGER",  "1-3, 2B", ".284 · 26 HR"};
                out.due_up[2] = {4, "CHISHOLM",   "1-2, BB", ".262 · 23 HR"};
                strlcpy(out.btw_pitcher_name, "LHP CROCHET", sizeof(out.btw_pitcher_name));
                strlcpy(out.btw_pitcher_stats, "6.0 IP · 82P · 7 K", sizeof(out.btw_pitcher_stats));
            }
            break;
        }

        case MODE_PREVIEW_PREGAME:
        case MODE_PREVIEW_ST_PREGAME: {
            out.state = STATE_PREGAME;
            out.is_spring_training = (mode == MODE_PREVIEW_ST_PREGAME);
            out.first_pitch_utc = now + (1L * 3600L) + (24L * 60L);
            if (out.is_spring_training) {
                strlcpy(out.away_record, "9-6", sizeof(out.away_record));
                strlcpy(out.home_record, "11-5", sizeof(out.home_record));
                strlcpy(out.series_footer, "SPRING TRAINING", sizeof(out.series_footer));
                strlcpy(out.pre_venue,   is_sfg ? "SCOTTSDALE STADIUM" : "STEINBRENNER FIELD", sizeof(out.pre_venue));
                strlcpy(out.pre_weather, is_sfg ? "78°F · CLEAR"       : "79°F · SUNNY",       sizeof(out.pre_weather));
                strlcpy(out.pre_tv,      is_sfg ? "NBCSBA"             : "YES",                sizeof(out.pre_tv));
            } else {
                snprintf(out.series_footer, sizeof(out.series_footer), "GAME 2 OF 3 · %s 1-0", tracked->tricode);
                strlcpy(out.pre_venue,   is_sfg ? "ORACLE PARK"          : "YANKEE STADIUM",      sizeof(out.pre_venue));
                strlcpy(out.pre_weather, is_sfg ? "63°F · PARTLY CLOUDY" : "74°F · MOSTLY SUNNY", sizeof(out.pre_weather));
                strlcpy(out.pre_tv,      is_sfg ? "NBCSBA"               : "YES",                 sizeof(out.pre_tv));
            }
            if (is_sfg) {
                strlcpy(out.away_prob_name, "RHP GLASNOW", sizeof(out.away_prob_name));
                strlcpy(out.away_prob_stats, "10-5 · 3.12 ERA", sizeof(out.away_prob_stats));
                strlcpy(out.home_prob_name, "RHP WEBB", sizeof(out.home_prob_name));
                strlcpy(out.home_prob_stats, "12-6 · 2.94 ERA", sizeof(out.home_prob_stats));
            } else {
                strlcpy(out.away_prob_name, "LHP CROCHET", sizeof(out.away_prob_name));
                strlcpy(out.away_prob_stats, "11-5 · 3.08 ERA", sizeof(out.away_prob_stats));
                strlcpy(out.home_prob_name, "RHP COLE", sizeof(out.home_prob_name));
                strlcpy(out.home_prob_stats, "12-4 · 2.86 ERA", sizeof(out.home_prob_stats));
            }
            break;
        }

        case MODE_PREVIEW_POSTGAME_WIN:
        case MODE_PREVIEW_ST_POSTGAME: {
            out.state = STATE_POSTGAME;
            out.is_spring_training = (mode == MODE_PREVIEW_ST_POSTGAME);
            out.inning = 9;
            out.away_runs = is_sfg ? 2 : 3;
            out.home_runs = is_sfg ? 5 : 6;
            out.away_hits = 6; out.away_errors = 1;
            out.home_hits = 11; out.home_errors = 0;

            if (out.is_spring_training) {
                strlcpy(out.tracked_summary, "SPRING TRAINING · OPENING DAY IN 18 DAYS", sizeof(out.tracked_summary));
            } else {
                snprintf(out.tracked_summary, sizeof(out.tracked_summary),
                         is_sfg ? "SFG 59-46 · W4 · 2ND NLW" : "%s 64-41 · W3 · 1ST %s",
                         tracked->tricode, tracked->div_short);
            }
            if (is_sfg) {
                strlcpy(out.win_pitcher, "WEBB (13-6)", sizeof(out.win_pitcher));
                strlcpy(out.loss_pitcher, "GLASNOW (10-6)", sizeof(out.loss_pitcher));
                strlcpy(out.save_pitcher, "WALKER (24)", sizeof(out.save_pitcher));
                out.performers[0] = {"CHAPMAN", "3-4 · 2B, HR · 3 RBI", "112.4 MPH MAX EV"};
                out.performers[1] = {"WEBB",    "7.0 IP · 1 ER · 8 K",  "94 PITCHES · 2.88 ERA"};
            } else {
                strlcpy(out.win_pitcher, "COLE (13-4)", sizeof(out.win_pitcher));
                strlcpy(out.loss_pitcher, "CROCHET (11-6)", sizeof(out.loss_pitcher));
                strlcpy(out.save_pitcher, "WEAVER (19)", sizeof(out.save_pitcher));
                out.performers[0] = {"JUDGE", "3-4 · 2 HR · 4 RBI", "115.1 MPH MAX EV"};
                out.performers[1] = {"COLE",  "7.0 IP · 2 ER · 9 K", "98 PITCHES · 2.82 ERA"};
            }
            break;
        }

        case MODE_PREVIEW_OFFDAY: {
            out.state = STATE_OFFDAY;
            strlcpy(out.tracked_record_streak, is_sfg ? "59-46 · W4" : "64-41 · W3",
                    sizeof(out.tracked_record_streak));
            snprintf(out.next_game_matchup, sizeof(out.next_game_matchup), "VS %s", rival->tricode);
            strlcpy(out.next_game_datetime, "TOMORROW · 4:05 PM", sizeof(out.next_game_datetime));
            strlcpy(out.next_game_detail,
                    is_sfg ? "WEBB VS YAMAMOTO" : "FRIED VS BELLO",
                    sizeof(out.next_game_detail));
            populate_division_standings(team_id, out);
            break;
        }

        case MODE_PREVIEW_ST_OFFDAY: {
            out.state = STATE_ST_OFFDAY;
            out.is_spring_training = true;
            snprintf(out.next_game_matchup, sizeof(out.next_game_matchup),
                     is_sfg ? "VS LAD" : "VS BOS");
            strlcpy(out.next_game_datetime, "TOMORROW · 1:05 PM", sizeof(out.next_game_datetime));
            strlcpy(out.next_game_detail,
                    is_sfg ? "SCOTTSDALE STADIUM" : "STEINBRENNER FIELD",
                    sizeof(out.next_game_detail));
            break;
        }

        case MODE_PREVIEW_OFFSEASON_CLOCK: {
            out.state = STATE_OFFSEASON;
            out.offseason_clock_enabled = true;
            out.next_st_utc = now + (83L * 86400L) + (11L * 3600L) + (24L * 60L);
            out.opening_day_utc = now + (117L * 86400L) + (9L * 3600L);
            break;
        }

        case MODE_PREVIEW_OFFSEASON:
        default: {
            out.state = STATE_OFFSEASON;
            out.offseason_clock_enabled = false; // Always preview the giant countdown hero
            out.next_st_utc = now + (22L * 86400L) + (11L * 3600L) + (24L * 60L);
            out.opening_day_utc = now + (56L * 86400L) + (9L * 3600L);
            break;
        }
    }
}
