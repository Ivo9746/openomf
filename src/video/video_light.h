/**
 * @file video_light.h
 * @brief Lighting as renderers draw it (OpenGL3-HD), made by the presentation side (game/presentation/lighting.h).
 * @copyright MIT License
 */

#ifndef VIDEO_LIGHT_H
#define VIDEO_LIGHT_H

#include <stdbool.h>

#define VIDEO_MAX_LIGHTS 32

/** @brief A point light: a hit, a block, an explosion. In 320x200 units, over the playfield. */
typedef struct video_light {
    float x, y;    ///< Centre
    float radius;  ///< Reach: no light at this distance and beyond
    float height;  ///< Above the picture, for surfaces with a normal map
    float r, g, b; ///< Colour times strength. 1 doubles the brightness of what is under the centre
} video_light;

/** @brief Lighting of one frame. */
typedef struct video_lighting {
    bool lit; ///< Light the playfield (arena light, point lights, emissive art)

    // Arena light: what the playfield is multiplied by, from the top of the playfield (y = 0) to the floor
    // (y = 200), and a directional key light that shows on surfaces with a normal map (flat ones get 1).
    float ambient_top[3];
    float ambient_bottom[3];
    float key_dir[3];   ///< Towards the light, normalised; z points out of the picture
    float key_strength; ///< 0..1: how much the key light shapes surfaces with a normal map
    float emissive;     ///< How much brighter emissive art is than its albedo

    float bloom; ///< Glow around bright light: 0 = off

    int light_count;
    video_light lights[VIDEO_MAX_LIGHTS];
} video_lighting;

#endif // VIDEO_LIGHT_H
