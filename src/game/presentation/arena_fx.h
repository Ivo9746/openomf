/**
 * @file arena_fx.h
 * @brief Arena ambience and glowing hazards for the OpenGL3-HD renderer (docs/hd-remaster/20-phase9-results.md).
 * @details Presentation only: nothing here is read by the simulation, and no random numbers of the game are used.
 *          Ambience (embers in the Fire Pit, sparks in the Power Plant, sand in the Desert...) is a function of the
 *          scene and the display time; the glow and light of hazards are a function of the snapshot and the time.
 *          Both therefore look the same at any frame rate, and after a rollback.
 * @copyright MIT License
 */

#ifndef ARENA_FX_H
#define ARENA_FX_H

#include "game/presentation/effects.h"
#include "game/presentation/render_snapshot.h"
#include "video/video_light.h"
#include <stdbool.h>

#define ARENA_FX_MAX_HAZARDS 64 ///< Hazards looked at per frame

/** @brief Levels of ambience: as hd_ambient. */
enum
{
    ARENA_FX_OFF = 0,
    ARENA_FX_LOW,
    ARENA_FX_HIGH,
};

/** @brief Where an object is drawn, in 320x200 units. */
typedef struct arena_fx_rect {
    float x, y, w, h;
} arena_fx_rect;

/**
 * @brief Where an object of a snapshot is drawn (as classic_render_object()).
 * @return false if the object has no surface (objects of render_snapshot_buffer_previous())
 */
bool arena_fx_object_rect(const snap_object *obj, arena_fx_rect *out);

/**
 * @brief Particles of the arena's ambience and of its hazards.
 * @param snapshot Snapshot that is drawn (its scene and hazards)
 * @param time Display time in ticks, as effects_build()
 * @param level ARENA_FX_*
 * @return Number of particles written to out, at most max
 */
int arena_fx_build(const render_snapshot *snapshot, float time, int level, fx_particle *out, int max);

/**
 * @brief Lights of the hazards in a snapshot.
 * @return Number of lights written to out, at most max
 */
int arena_fx_lights(const render_snapshot *snapshot, float time, int level, video_light *out, int max);

/**
 * @brief The hazards of a snapshot.
 * @return Number written to out, at most max
 */
int arena_fx_hazards(const render_snapshot *snapshot, arena_fx_rect *out, int max);

#endif // ARENA_FX_H
