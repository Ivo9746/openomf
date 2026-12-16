/**
 * @file effects.h
 * @brief Particle effects (sparks, dust, explosions) made from presentation events.
 * @details Presentation only: nothing here is read by the simulation, and nothing is cloned for rollback.
 *
 *          Each event that has an effect starts a burst. A burst stores only the event (tick, type, place, facing)
 *          and a seed made from its key; every particle is a closed-form function of the seed and the time since the
 *          event. There is no per-frame state: the same burst at the same time always looks the same, whatever the
 *          frame rate, and a burst that starts late (after a rollback) is drawn as far along as it would have been.
 *
 *          Rollback: every event has a key (tick, type, player, and its number among events with the same tick,
 *          type and player). After a PRESENTATION_EVENT_REWIND to tick R, the keys of ticks R and later are pending.
 *          An event that comes again with a pending key confirms it and keeps its burst (no duplicate). A key that
 *          stays pending once the simulation is past its tick did not happen after all: its burst is removed. An
 *          event with a new key starts its burst late. The same applies when stepping back through a REC.
 * @copyright MIT License
 */

#ifndef EFFECTS_H
#define EFFECTS_H

#include "game/presentation/presentation_events.h"
#include "utils/path.h"
#include "video/video_light.h"
#include "video/video_particle.h"
#include <stdbool.h>
#include <stdint.h>

#define EFFECTS_MAX_BURSTS 128
#define EFFECTS_MAX_KEYS 1024      // keys remembered for matching after a rollback
#define EFFECTS_KEY_TICKS 600      // ... for this many ticks: farther back than any rollback goes
#define EFFECTS_MAX_PARTICLES 4096 // drawn per frame
#define EFFECTS_FLOOR_Y 190.0f     // ARENA_FLOOR: debris stops there

typedef video_particle_shape fx_shape;
#define FX_SHAPE_GLOW VIDEO_PARTICLE_GLOW
#define FX_SHAPE_STREAK VIDEO_PARTICLE_STREAK
#define FX_SHAPE_SMOKE VIDEO_PARTICLE_SMOKE
#define FX_SHAPE_CHUNK VIDEO_PARTICLE_CHUNK
typedef video_particle fx_particle;

typedef struct effects_stats {
    uint64_t bursts;    ///< Bursts started
    uint64_t late;      ///< ... of those, started after their tick (new after a rollback)
    uint64_t matched;   ///< Events after a rollback that were already shown
    uint64_t cancelled; ///< Bursts removed because a rollback undid their event
    uint64_t dropped;   ///< Particles not drawn: more than EFFECTS_MAX_PARTICLES in a frame
} effects_stats;

/** @brief Forget all bursts and keys, and skip the events written so far. */
void effects_reset(void);

/**
 * @brief Read the new presentation events.
 * @param tick Tick of the latest snapshot: the simulation has finished the ticks before it
 * @param scene_id Scene of the latest snapshot; effects end when it changes
 * @param log Write started and cancelled bursts to the effects trace (if one is open)
 */
void effects_update(uint32_t tick, unsigned int scene_id, bool log);

/**
 * @brief The particles to draw.
 * @param time Display time in ticks: the tick before the latest one plus the interpolation alpha
 * @return Number of particles written to out, at most max
 */
int effects_build(float time, fx_particle *out, int max);

/**
 * @brief The lights of the bursts: a flash at a hit, a glow that dies down after an explosion.
 * @details Lights belong to bursts, so a rollback neither repeats nor loses them (see above).
 * @param time Display time in ticks, as for effects_build()
 * @return Number of lights written to out, at most max: the strongest ones if there are more
 */
int effects_build_lights(float time, video_light *out, int max);

/** @brief Number of bursts that are still drawn at their event's tick, for tests. */
int effects_active_bursts(void);

const effects_stats *effects_get_stats(void);

/**
 * @brief Log every started and cancelled burst ("<tick> <event> p<player> <x> <y>", "<tick> cancel ...").
 * @details Started bursts use the format of the presentation trace's event lines, so a REC's effects trace can be
 *          compared with its presentation golden: each event once, none missing.
 */
bool effects_trace_open(const path *filename);
void effects_trace_close(void);

#endif // EFFECTS_H
