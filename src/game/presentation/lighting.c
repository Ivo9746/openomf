#include "game/presentation/lighting.h"
#include "game/common_defines.h"
#include "game/presentation/effects.h"
#include <math.h>
#include <string.h>

#define PLAYFIELD_H 200.0f
#define EMISSIVE_GAIN 1.5f
#define TONE_KNEE 0.95f

// Ambient light is a multiplier close to 1: the arenas keep their look, the light gives them a direction and a
// mood. The key light only shows on surfaces with a normal map.
// clang-format off
static const arena_light arenas[] = {
    // Stadium: floodlights high above, cool white
    [SCENE_ARENA0 - SCENE_ARENA0] = {{1.03f, 1.03f, 1.05f}, {0.93f, 0.93f, 0.95f}, {-0.2f, -1.0f, 0.8f}, 0.6f, 0.0f, 0.0f},
    // Danger Room: cold, even light
    [SCENE_ARENA1 - SCENE_ARENA0] = {{0.97f, 0.99f, 1.05f}, {0.9f, 0.92f, 0.99f}, {0.0f, -1.0f, 1.0f}, 0.4f, 0.0f, 0.0f},
    // Power Plant: blue light that flickers with the arcs
    [SCENE_ARENA2 - SCENE_ARENA0] = {{0.93f, 0.97f, 1.08f}, {0.93f, 0.96f, 1.05f}, {0.3f, -1.0f, 0.7f}, 0.6f, 0.06f, 0.25f},
    // Fire Pit: warm light from below that flickers like flames
    [SCENE_ARENA3 - SCENE_ARENA0] = {{0.9f, 0.87f, 0.86f}, {1.1f, 0.98f, 0.86f}, {0.0f, 1.0f, 0.8f}, 0.7f, 0.05f, 0.15f},
    // Desert: low, warm sun
    [SCENE_ARENA4 - SCENE_ARENA0] = {{1.05f, 1.02f, 0.96f}, {1.0f, 0.96f, 0.9f}, {-1.0f, -0.6f, 0.6f}, 0.7f, 0.0f, 0.0f},
};
// clang-format on

bool lighting_arena(unsigned int scene_id, arena_light *out) {
    if(scene_id < SCENE_ARENA0 || scene_id > SCENE_ARENA4) {
        return false;
    }
    *out = arenas[scene_id - SCENE_ARENA0];
    return true;
}

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352dU;
    x ^= x >> 15;
    x *= 0x846ca68bU;
    x ^= x >> 16;
    return x;
}

// Smooth noise in 0..1 over time: a random value at every whole step, blended between.
static float smooth_noise(float u) {
    const float i = floorf(u);
    const float t = u - i;
    const float a = (float)(hash32((uint32_t)(int32_t)i * 0x9e3779b9U) >> 8) / 16777216.0f;
    const float b = (float)(hash32((uint32_t)(int32_t)(i + 1.0f) * 0x9e3779b9U) >> 8) / 16777216.0f;
    return a + (b - a) * t * t * (3.0f - 2.0f * t);
}

bool lighting_build(unsigned int scene_id, float time, bool lit, float bloom, video_lighting *out) {
    memset(out, 0, sizeof(*out));
    for(int c = 0; c < 3; c++) {
        out->ambient_top[c] = out->ambient_bottom[c] = 1.0f;
    }
    out->key_dir[2] = 1.0f;
    arena_light a;
    if(!lighting_arena(scene_id, &a)) {
        return false; // menus and cutscenes stay as they are
    }
    out->bloom = bloom;
    if(!lit) {
        return bloom > 0.0f;
    }
    out->lit = true;
    float scale = 1.0f;
    if(a.flicker > 0.0f) {
        scale = 1.0f - a.flicker * smooth_noise(time * a.flicker_rate);
    }
    for(int c = 0; c < 3; c++) {
        out->ambient_top[c] = a.ambient_top[c] * scale;
        out->ambient_bottom[c] = a.ambient_bottom[c] * scale;
    }
    const float len = sqrtf(a.key_dir[0] * a.key_dir[0] + a.key_dir[1] * a.key_dir[1] + a.key_dir[2] * a.key_dir[2]);
    for(int c = 0; c < 3; c++) {
        out->key_dir[c] = a.key_dir[c] / len;
    }
    out->key_strength = a.key_strength;
    out->emissive = EMISSIVE_GAIN;
    out->light_count = effects_build_lights(time, out->lights, VIDEO_MAX_LIGHTS);
    return true;
}

float lighting_bloom_strength(int level) {
    static const float strengths[] = {0.0f, 0.6f, 1.2f};
    return level >= 0 && level < 3 ? strengths[level] : 0.0f;
}

float lighting_ambient_at(const video_lighting *l, int channel, float y) {
    const float t = fminf(fmaxf(y / PLAYFIELD_H, 0.0f), 1.0f);
    return l->ambient_top[channel] + (l->ambient_bottom[channel] - l->ambient_top[channel]) * t;
}

float lighting_roll_off(float m) {
    if(m <= TONE_KNEE) {
        return m;
    }
    const float r = 1.0f - TONE_KNEE;
    return TONE_KNEE + r * (1.0f - expf(-(m - TONE_KNEE) / r));
}
