/**
 * @file interpolation.h
 * @brief Snapshot interpolation: draw the game between its last two ticks (docs/hd-remaster/16-phase6-results.md).
 * @details A dynamic tick lasts 8 to 68 ms, depending on the game speed, while the screen refreshes every 7 to
 *          17 ms. Drawing the latest tick only makes things jump once per tick. Interpolation draws every object at
 *          its place between the previous and the current tick instead, by the fraction of the tick that has passed.
 *          It is presentation only: it reads two snapshots and writes a third, and never touches the simulation.
 * @copyright MIT License
 */

#ifndef INTERPOLATION_H
#define INTERPOLATION_H

#include "game/presentation/render_snapshot.h"

/**
 * @brief An object that moved further than this in one tick, in 320x200 units on either axis, jumped and is drawn
 *        where it is now, as in the original.
 * @details Measured over all RECs and 33 AI matches: HARs walk, fly and get knocked back by up to about 30 units in
 *          one tick. Larger moves are teleports, HARs placed at their start for a new round, and throws that move
 *          the victim with the thrower's frames; drawing those halfway would show them where they never were.
 */
#define INTERP_TELEPORT_UNITS 32

typedef struct interp_stats {
    uint64_t frames;       ///< Frames that were interpolated
    uint64_t moved;        ///< Objects drawn between two ticks
    uint64_t new_objects;  ///< Objects with no previous tick, drawn where they are now
    uint64_t teleports;    ///< Objects that jumped, drawn where they are now
    uint64_t reset_frames; ///< Frames drawn without interpolation: scene change, rewind, a gap in the ticks
} interp_stats;

/**
 * @brief Can the two snapshots be interpolated at all?
 * @details Not after a scene change, a rewind or a new match (the tick goes back), or after a gap of more than one
 *          tick. Hit pause repeats a tick number, which is fine.
 */
bool render_snapshot_can_interpolate(const render_snapshot *previous, const render_snapshot *current);

/**
 * @brief Write into out what to draw at the given fraction of the tick after previous.
 * @param previous Snapshot of the tick before. Its surface pointers may be NULL: only positions are read.
 * @param current Snapshot of the latest tick. Everything except positions comes from here.
 * @param alpha 0 draws the positions of previous, 1 (or more) draws current as it is.
 * @param out Gets a copy of current with interpolated positions. Must not be previous or current.
 * @param stats Counters to add to, or NULL.
 */
void render_snapshot_interpolate(const render_snapshot *previous, const render_snapshot *current, float alpha,
                                 render_snapshot *out, interp_stats *stats);

#endif // INTERPOLATION_H
