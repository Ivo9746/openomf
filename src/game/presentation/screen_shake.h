/**
 * @file screen_shake.h
 * @brief Screen shake v2: the original shake, drawn smoothly between ticks and at a chosen strength.
 * @details The simulation counts a shake down once per tick, and the original moves the screen by
 *          sin(n) * 5 * n / 15 whole units, n being the counter. Screen shake v2 uses the same curve, but follows the
 *          counter between two ticks (the interpolation alpha) and keeps the fraction of a unit. Presentation only.
 * @copyright MIT License
 */

#ifndef SCREEN_SHAKE_H
#define SCREEN_SHAKE_H

#include "game/presentation/render_snapshot.h"

typedef enum screen_shake_mode
{
    SCREEN_SHAKE_CLASSIC = 0, ///< As the original: whole units, once per tick
    SCREEN_SHAKE_SMOOTH,
    SCREEN_SHAKE_REDUCED, ///< Smooth, at half strength
    SCREEN_SHAKE_OFF,
    SCREEN_SHAKE_MODE_COUNT
} screen_shake_mode;

/** @brief Offset of the original curve for counter value n (fractions allowed), in units. */
float screen_shake_curve(float n);

/**
 * @brief Where to draw the screen.
 * @param previous Snapshot of the tick before, or NULL
 * @param current Latest snapshot
 * @param alpha How far the display time is from the previous tick to the current one (0..1)
 */
void screen_shake_offset(const render_snapshot *previous, const render_snapshot *current, float alpha,
                         screen_shake_mode mode, float *x, float *y);

#endif // SCREEN_SHAKE_H
