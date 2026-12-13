/**
 * @file state_trace.h
 * @brief Per-tick simulation state trace, used by regression tests.
 * @details When enabled with --state-trace, every arena dynamic tick writes one line:
 *          "<tick> <int_tick> <arena_state_hash> <full_state_hash>", where int_tick (ticks including hit
 *          pause) counts from the arena's first tick: before that it also counts menu/VS screen ticks, whose
 *          number depends on wall-clock timing. Header lines separate recordings
 *          ("# rec <index> <file>") and other matches ("# arena <scene> har <p1> <p2> pilot <p1> <p2>").
 *          Ticks after a recording's last input, or after
 *          the arena has requested a scene change, are not written: how many of those run before the
 *          scene actually switches depends on wall-clock timing (static ticks), not on the simulation.
 *          Traces are compared against golden
 *          files to prove that changes do not alter the simulation.
 * @copyright MIT License
 */

#ifndef STATE_TRACE_H
#define STATE_TRACE_H

#include "utils/path.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct game_state_t game_state;

/**
 * @brief Open the trace file. Does nothing if the path is not set.
 * @return false if the path is set but the file could not be opened.
 */
bool state_trace_open(const path *filename);

/** @brief Close the trace file, if open. */
void state_trace_close(void);

/** @brief Write one trace line for the current tick. Call after the simulation tick has completed. */
void state_trace_tick(game_state *gs);

/** @brief True if the current tick is part of the regression traces (see the file comment for what is left out). */
bool state_trace_covers_tick(game_state *gs);

/**
 * @brief Hash of everything the simulation owns that can be compared tick by tick:
 *        all objects (position, velocity, animation, sprite, group/layer), HAR combat state,
 *        both RNG states, hit pause and screen shake.
 */
uint32_t state_trace_full_hash(game_state *gs);

#endif // STATE_TRACE_H
