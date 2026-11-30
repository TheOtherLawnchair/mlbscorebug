#pragma once

#include "scorebug_model.h"
#include <stdbool.h>
#include <stdint.h>

enum MlbPollError : uint8_t {
    MLB_ERR_NONE = 0,
    MLB_ERR_DNS,
    MLB_ERR_API
};

// Initializes MLB API client state (PSRAM JSON allocator, caches).
void mlb_api_init();

// Performs one full poll cycle against https://statsapi.mlb.com for `team_id`,
// populating `out`. When `postseason_auto_follow` is true and the tracked team
// has no active/held game, automatically follows the best active MLB Postseason game.
// Returns true on successful fetch & parse.
bool mlb_api_poll(uint16_t team_id, bool postseason_auto_follow, ScorebugSnapshot& out);

// Returns adaptive polling interval (ms) for the current snapshot state.
uint32_t mlb_api_poll_interval_ms(const ScorebugSnapshot& snap);

// Invalidate cached season countdowns / standings when team_id changes.
void mlb_api_reset_cache();

// Diagnostic helpers for remote troubleshooting (ERR-DNS / ERR-API + STATUS CLI).
MlbPollError mlb_api_last_error();
int mlb_api_last_http_code();
const char* mlb_api_last_error_str();
