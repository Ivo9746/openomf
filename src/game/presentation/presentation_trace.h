/**
 * @file presentation_trace.h
 * @brief Log of what the presentation side receives, used by regression tests.
 * @details When enabled with --presentation-trace, fights write one line per presentation event
 *          ("<tick> <event> p<player> <x> <y>") and one per change in the HUD values
 *          ("<tick> hud <health 1> <health 2> <score 1> <score 2>"), and one per change in the screen shake offset
 *          ("<tick> shake <x> <y>"). Covers the same ticks as the state trace.
 *          The last line counts the memory allocations that building and drawing snapshots needed ("# allocations
 *          <n>"). It must be 0; only test-enabled builds count them.
 * @copyright MIT License
 */

#ifndef PRESENTATION_TRACE_H
#define PRESENTATION_TRACE_H

#include "game/presentation/render_snapshot.h"
#include "utils/path.h"
#include <stdbool.h>
#include <stddef.h>

/**
 * @brief Open the trace file. Does nothing if the path is not set.
 * @return false if the path is set but the file could not be opened.
 */
bool presentation_trace_open(const path *filename);

/** @brief Write the last line and close the trace file, if open. */
void presentation_trace_close(void);

/** @brief Write what happened in the tick that the snapshot belongs to. */
void presentation_trace_tick(game_state *gs, const render_snapshot *snapshot);

/** @brief Add to the allocation total. */
void presentation_trace_add_allocations(size_t count);

#endif // PRESENTATION_TRACE_H
