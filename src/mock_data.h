#pragma once

#include "scorebug_model.h"

// Builds realistic mock ScorebugSnapshot data for any preview mode, respecting
// the currently configured team_id (with rich tailored rosters for NYY 147,
// SFG 137, and clean dynamic generation for all other 28 MLB clubs).
void mock_build_snapshot(DisplayMode mode, uint16_t team_id, ScorebugSnapshot& out);

// Returns the preview mode for a given step in PREVIEW_CYCLE (0..8).
DisplayMode mock_cycle_mode_for_step(uint8_t step);
uint8_t mock_cycle_step_count();
