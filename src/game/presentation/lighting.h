/**
 * @file lighting.h
 * @brief Arena light and the lights of effects, for the OpenGL3-HD renderer (docs/hd-remaster/19-phase8-results.md).
 * @details Presentation only: nothing here is read by the simulation. The light of a frame depends only on the scene,
 *          the display time and the effects (effects.h), so it looks the same at any frame rate and after a rollback.
 * @copyright MIT License
 */

#ifndef LIGHTING_H
#define LIGHTING_H

#include "video/video_light.h"
#include <stdbool.h>

/** @brief The light of one arena. */
typedef struct arena_light {
    float ambient_top[3];    ///< Multiplier at the top of the playfield
    float ambient_bottom[3]; ///< ... and at the floor
    float key_dir[3];        ///< Towards the key light (not normalised)
    float key_strength;
    float flicker;      ///< The ambient light varies by up to this fraction (power plant arcs, fire)
    float flicker_rate; ///< ... this often per tick
} arena_light;

/**
 * @brief The light of a scene.
 * @return false if the scene is not an arena: it is not lit
 */
bool lighting_arena(unsigned int scene_id, arena_light *out);

/**
 * @brief Lighting of a frame.
 * @param scene_id Scene of the snapshot that is drawn
 * @param time Display time in ticks (effects_build())
 * @param lit Arena light and the lights of effects
 * @param bloom 0 = no glow
 * @param out Written in full
 * @return false outside arenas, or with neither light nor bloom: nothing to do, the picture stays as it is
 */
bool lighting_build(unsigned int scene_id, float time, bool lit, float bloom, video_lighting *out);

/** @brief Bloom strength of a hd_bloom level (off, low, high). */
float lighting_bloom_strength(int level);

/**
 * @brief What the arena light multiplies a channel by at height y (320x200 units), on a flat surface.
 * @details The same formula as shaders/hd_scene.frag, for tests.
 */
float lighting_ambient_at(const video_lighting *l, int channel, float y);

/**
 * @brief The tone curve of shaders/hd_final.frag for the brightest channel of a colour, for tests.
 * @details Exactly m up to the knee (0.95), then rolling off smoothly towards 1 instead of clipping.
 */
float lighting_roll_off(float m);

#endif // LIGHTING_H
