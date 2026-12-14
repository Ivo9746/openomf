/**
 * @file video_particle.h
 * @brief A particle as renderers draw it (OpenGL3-HD), made by the presentation side (game/presentation/effects.h).
 * @copyright MIT License
 */

#ifndef VIDEO_PARTICLE_H
#define VIDEO_PARTICLE_H

typedef enum video_particle_shape
{
    VIDEO_PARTICLE_GLOW = 0, ///< Soft round light
    VIDEO_PARTICLE_STREAK,   ///< Spark: a short line along its velocity
    VIDEO_PARTICLE_SMOKE,    ///< Soft puff with a ragged edge
    VIDEO_PARTICLE_CHUNK,    ///< Hard-edged piece of debris
} video_particle_shape;

/** @brief One particle: a quad in 320x200 units, on top of the game objects. */
typedef struct video_particle {
    float x, y;       ///< Centre
    float ax, ay;     ///< Half length and direction of the long axis (streaks, chunks); (0, 0) for round shapes
    float size;       ///< Half width
    float r, g, b, a; ///< Premultiplied colour. a = 0 adds light; a > 0 covers what is behind
    float shape;      ///< video_particle_shape
    float variant;    ///< 0..1, varies the shape between particles
} video_particle;

#endif // VIDEO_PARTICLE_H
