#include "common.h"
#include "game/common_defines.h"
#include "game/presentation/effects.h"
#include "game/presentation/lighting.h"
#include "game/presentation/presentation_events.h"

#include <math.h>
#include <string.h>

#define SCENE SCENE_ARENA0

static video_light first[VIDEO_MAX_LIGHTS];
static video_light second[VIDEO_MAX_LIGHTS];
static video_lighting lighting;

static void push(presentation_event_type type, uint32_t tick, int x, bool replayed) {
    presentation_event ev = {0};
    ev.type = type;
    ev.tick = tick;
    ev.pos = vec2i_create(x, 120);
    ev.direction = 1;
    ev.replayed = replayed;
    presentation_events_push(&ev);
}

// A hit lights up where it happens, briefly.
static void test_hit_light(void) {
    effects_reset();
    push(PRESENTATION_EVENT_HIT, 10, 160, false);
    effects_update(11, SCENE, false);
    CU_ASSERT_EQUAL(effects_build_lights(9.5f, first, VIDEO_MAX_LIGHTS), 0);
    CU_ASSERT_EQUAL(effects_build_lights(10.5f, first, VIDEO_MAX_LIGHTS), 1);
    CU_ASSERT_DOUBLE_EQUAL(first[0].x, 160.0, 0.001);
    CU_ASSERT_DOUBLE_EQUAL(first[0].y, 120.0, 0.001);
    CU_ASSERT_TRUE(first[0].radius > 0.0f && first[0].height > 0.0f);
    CU_ASSERT_TRUE(first[0].r > 0.0f && first[0].r >= first[0].b); // warm
    // It fades
    CU_ASSERT_EQUAL(effects_build_lights(14.0f, second, VIDEO_MAX_LIGHTS), 1);
    CU_ASSERT_TRUE(second[0].r < first[0].r);
    CU_ASSERT_EQUAL(effects_build_lights(200.0f, first, VIDEO_MAX_LIGHTS), 0);
}

// Lights come from the bursts of effects.c: after a rollback that replays the hit there is still one light, the same.
static void test_rewind_one_light(void) {
    effects_reset();
    push(PRESENTATION_EVENT_HIT, 10, 160, false);
    effects_update(11, SCENE, true);
    const int n = effects_build_lights(12.0f, first, VIDEO_MAX_LIGHTS);
    CU_ASSERT_EQUAL(n, 1);

    presentation_events_rewind(8);
    push(PRESENTATION_EVENT_HIT, 10, 160, true);
    effects_update(12, SCENE, true);
    CU_ASSERT_EQUAL(effects_build_lights(12.0f, second, VIDEO_MAX_LIGHTS), n);
    CU_ASSERT_EQUAL(memcmp(first, second, (size_t)n * sizeof(video_light)), 0);
}

// A hit that a rollback undoes takes its light with it.
static void test_rewind_cancels_light(void) {
    effects_reset();
    push(PRESENTATION_EVENT_HIT, 10, 160, false);
    effects_update(11, SCENE, false);
    presentation_events_rewind(8);
    effects_update(11, SCENE, false);
    CU_ASSERT_EQUAL(effects_build_lights(11.0f, first, VIDEO_MAX_LIGHTS), 0);
}

// More lights than fit: the strongest are kept.
static void test_light_limit(void) {
    effects_reset();
    for(int i = 0; i < VIDEO_MAX_LIGHTS + 8; i++) {
        push(PRESENTATION_EVENT_BLOCK, 10, i * 5, false);
    }
    push(PRESENTATION_EVENT_DESTRUCTION, 10, 300, false);
    effects_update(11, SCENE, false);
    const int n = effects_build_lights(13.0f, first, VIDEO_MAX_LIGHTS);
    CU_ASSERT_EQUAL(n, VIDEO_MAX_LIGHTS);
    bool has_destruction = false;
    for(int i = 0; i < n; i++) {
        has_destruction = has_destruction || first[i].x == 300.0f;
    }
    CU_ASSERT_TRUE(has_destruction);
    CU_ASSERT_EQUAL(effects_build_lights(13.0f, second, 4), 4);
}

// Every arena has light; menus and cutscenes have none, and are never lit.
static void test_arena_table(void) {
    arena_light a;
    for(unsigned s = SCENE_ARENA0; s <= SCENE_ARENA4; s++) {
        CU_ASSERT_TRUE(lighting_arena(s, &a));
        for(int c = 0; c < 3; c++) {
            CU_ASSERT_TRUE(a.ambient_top[c] > 0.7f && a.ambient_top[c] < 1.3f);
            CU_ASSERT_TRUE(a.ambient_bottom[c] > 0.7f && a.ambient_bottom[c] < 1.3f);
        }
        CU_ASSERT_TRUE(a.key_strength >= 0.0f && a.key_strength <= 1.0f);
        CU_ASSERT_TRUE(a.flicker >= 0.0f && a.flicker < 0.2f);
        CU_ASSERT_TRUE(lighting_build(s, 20.0f, true, 0.0f, &lighting));
        CU_ASSERT_TRUE(lighting.lit);
        const float len = sqrtf(lighting.key_dir[0] * lighting.key_dir[0] + lighting.key_dir[1] * lighting.key_dir[1] +
                                lighting.key_dir[2] * lighting.key_dir[2]);
        CU_ASSERT_DOUBLE_EQUAL(len, 1.0, 0.0001);
    }
    CU_ASSERT_FALSE(lighting_arena(SCENE_MENU, &a));
    CU_ASSERT_FALSE(lighting_build(SCENE_MENU, 20.0f, true, 1.2f, &lighting));
    CU_ASSERT_FALSE(lighting_build(SCENE_ARENA0, 20.0f, false, 0.0f, &lighting));
    // Bloom alone: not lit
    CU_ASSERT_TRUE(lighting_build(SCENE_ARENA0, 20.0f, false, 0.6f, &lighting));
    CU_ASSERT_FALSE(lighting.lit);
    CU_ASSERT_DOUBLE_EQUAL(lighting.bloom, 0.6, 0.0001);
    CU_ASSERT_EQUAL(lighting.light_count, 0);
    CU_ASSERT_DOUBLE_EQUAL(lighting_bloom_strength(0), 0.0, 0.0001);
    CU_ASSERT_TRUE(lighting_bloom_strength(2) > lighting_bloom_strength(1));
}

// The ambient light runs from the top of the playfield to the floor; flicker only where an arena has it, and the
// same at the same time.
static void test_ambient(void) {
    arena_light a;
    lighting_arena(SCENE_ARENA0, &a);
    effects_reset();
    lighting_build(SCENE_ARENA0, 20.0f, true, 0.0f, &lighting);
    for(int c = 0; c < 3; c++) {
        CU_ASSERT_DOUBLE_EQUAL(lighting_ambient_at(&lighting, c, 0.0f), a.ambient_top[c], 0.0001);
        CU_ASSERT_DOUBLE_EQUAL(lighting_ambient_at(&lighting, c, 200.0f), a.ambient_bottom[c], 0.0001);
        CU_ASSERT_DOUBLE_EQUAL(lighting_ambient_at(&lighting, c, 100.0f),
                               (a.ambient_top[c] + a.ambient_bottom[c]) / 2.0f, 0.0001);
    }
    video_lighting other;
    lighting_build(SCENE_ARENA0, 33.3f, true, 0.0f, &other);
    CU_ASSERT_DOUBLE_EQUAL(other.ambient_top[0], lighting.ambient_top[0], 0.0001); // no flicker in the stadium

    lighting_arena(SCENE_ARENA2, &a);
    lighting_build(SCENE_ARENA2, 20.0f, true, 0.0f, &lighting);
    lighting_build(SCENE_ARENA2, 20.0f, true, 0.0f, &other);
    CU_ASSERT_EQUAL(memcmp(&lighting, &other, sizeof(lighting)), 0);
    bool varies = false;
    for(int i = 1; i < 50; i++) {
        lighting_build(SCENE_ARENA2, 20.0f + (float)i * 1.7f, true, 0.0f, &other);
        varies = varies || fabsf(other.ambient_top[2] - lighting.ambient_top[2]) > 0.001f;
        // Flicker only dims, by up to the arena's flicker
        CU_ASSERT_TRUE(other.ambient_top[2] <= a.ambient_top[2] + 0.0001f);
        CU_ASSERT_TRUE(other.ambient_top[2] >= a.ambient_top[2] * (1.0f - a.flicker) - 0.0001f);
    }
    CU_ASSERT_TRUE(varies);
}

// Below the knee the tone curve changes nothing; above it, it rises smoothly and stays below white.
static void test_tone_curve(void) {
    for(int i = 0; i <= 95; i++) {
        const float m = (float)i / 100.0f;
        CU_ASSERT_EQUAL(lighting_roll_off(m), m);
    }
    float previous = lighting_roll_off(0.95f);
    for(int i = 1; i <= 400; i++) {
        const float m = 0.95f + (float)i * 0.01f;
        const float v = lighting_roll_off(m);
        if(m <= 1.2f) {
            CU_ASSERT_TRUE(v > previous && v < 1.0f); // further on it reaches 1.0 in float precision
        }
        CU_ASSERT_TRUE(v >= previous && v <= 1.0f);
        previous = v;
    }
    CU_ASSERT_TRUE(lighting_roll_off(1.0f) < 1.0f && lighting_roll_off(1.0f) > 0.97f);
    CU_ASSERT_TRUE(lighting_roll_off(10.0f) > 0.999f);
}

void lighting_test_suite(CU_pSuite suite) {
    ADD_TEST("Test lighting: a hit lights up briefly", test_hit_light);
    ADD_TEST("Test lighting after a rollback: one light", test_rewind_one_light);
    ADD_TEST("Test lighting after a rollback: undone hits go dark", test_rewind_cancels_light);
    ADD_TEST("Test lighting: the strongest lights are kept", test_light_limit);
    ADD_TEST("Test lighting: arena table", test_arena_table);
    ADD_TEST("Test lighting: ambient light and flicker", test_ambient);
    ADD_TEST("Test lighting: tone curve", test_tone_curve);
}
