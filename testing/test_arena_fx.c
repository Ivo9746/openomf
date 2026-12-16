#include "common.h"
#include "game/common_defines.h"
#include "game/presentation/arena_fx.h"
#include "game/protos/object.h"
#include "utils/fixedpt.h"
#include "video/enums.h"

#include <math.h>
#include <string.h>

// Snapshots are large: keep them out of the stack.
static render_snapshot snap;
static fx_particle first[EFFECTS_MAX_PARTICLES];
static fx_particle second[EFFECTS_MAX_PARTICLES];
static video_light lights[VIDEO_MAX_LIGHTS];
static surface test_sprite;

static snap_object *add_object(int x, int y, bool hazard) {
    snap_object *obj = &snap.objects[snap.count++];
    memset(obj, 0, sizeof(*obj));
    obj->object_id = (uint32_t)snap.count;
    obj->layer = SNAP_LAYER_MIDDLE;
    obj->player_id = -1;
    obj->pos = vec2pt_create(fixedpt_fromint(x), fixedpt_fromint(y));
    obj->surface = &test_sprite;
    obj->x_percent = 1.0f;
    obj->y_percent = 1.0f;
    obj->opacity = 255;
    obj->hazard = hazard;
    obj->anchor = VIDEO_ANCHOR_PLAYFIELD;
    return obj;
}

static void setup(unsigned int scene_id) {
    memset(&snap, 0, sizeof(snap));
    memset(&test_sprite, 0, sizeof(test_sprite));
    test_sprite.w = test_sprite.render_w = 20;
    test_sprite.h = test_sprite.render_h = 10;
    snap.scene_id = scene_id;
    snap.tick = 500;
}

// Ambience depends on the scene and the time only: the same frame twice is the same picture, whatever came before.
static void test_ambience_is_a_function_of_time(void) {
    for(unsigned int scene = SCENE_ARENA0; scene <= SCENE_ARENA4; scene++) {
        setup(scene);
        const int a = arena_fx_build(&snap, 1234.5f, ARENA_FX_HIGH, first, EFFECTS_MAX_PARTICLES);
        arena_fx_build(&snap, 99.0f, ARENA_FX_HIGH, second, EFFECTS_MAX_PARTICLES); // another frame in between
        const int b = arena_fx_build(&snap, 1234.5f, ARENA_FX_HIGH, second, EFFECTS_MAX_PARTICLES);
        CU_ASSERT_TRUE(a > 0);
        CU_ASSERT_EQUAL_FATAL(a, b);
        CU_ASSERT_EQUAL(memcmp(first, second, sizeof(fx_particle) * (size_t)a), 0);
    }
}

// Only arenas have ambience; OFF draws nothing; LOW draws fewer particles than HIGH.
static void test_ambience_levels(void) {
    setup(SCENE_MENU);
    CU_ASSERT_EQUAL(arena_fx_build(&snap, 1000.0f, ARENA_FX_HIGH, first, EFFECTS_MAX_PARTICLES), 0);
    for(unsigned int scene = SCENE_ARENA0; scene <= SCENE_ARENA4; scene++) {
        setup(scene);
        CU_ASSERT_EQUAL(arena_fx_build(&snap, 1000.0f, ARENA_FX_OFF, first, EFFECTS_MAX_PARTICLES), 0);
        int low = 0, high = 0;
        for(int t = 0; t < 2000; t += 50) {
            low += arena_fx_build(&snap, (float)t, ARENA_FX_LOW, first, EFFECTS_MAX_PARTICLES);
            high += arena_fx_build(&snap, (float)t, ARENA_FX_HIGH, first, EFFECTS_MAX_PARTICLES);
        }
        CU_ASSERT_TRUE(low > 0);
        CU_ASSERT_TRUE(low < high);
        CU_ASSERT_TRUE(high < 40 * 400); // a few hundred particles a frame at most
        // Never more than asked for
        CU_ASSERT_TRUE(arena_fx_build(&snap, 1000.0f, ARENA_FX_HIGH, first, 3) <= 3);
    }
}

// Particles stay near the screen and have sane values.
static void test_ambience_particles_are_sane(void) {
    for(unsigned int scene = SCENE_ARENA0; scene <= SCENE_ARENA4; scene++) {
        setup(scene);
        for(int t = 0; t < 3000; t += 37) {
            const int n = arena_fx_build(&snap, (float)t + 0.25f, ARENA_FX_HIGH, first, EFFECTS_MAX_PARTICLES);
            for(int i = 0; i < n; i++) {
                const fx_particle *p = &first[i];
                CU_ASSERT_TRUE(isfinite(p->x) && isfinite(p->y) && isfinite(p->size));
                CU_ASSERT_TRUE(p->x > -200.0f && p->x < 520.0f && p->y > -200.0f && p->y < 400.0f);
                CU_ASSERT_TRUE(p->size > 0.0f);
                CU_ASSERT_TRUE(p->r >= 0.0f && p->g >= 0.0f && p->b >= 0.0f && p->a >= 0.0f);
                CU_ASSERT_TRUE(p->r <= 1.5f && p->g <= 1.5f && p->b <= 1.5f && p->a <= 1.0f);
            }
        }
    }
}

// Where an object is drawn: as classic_render_object(), also mirrored.
static void test_object_rect(void) {
    setup(SCENE_ARENA2);
    snap_object *o = add_object(100, 150, true);
    o->sprite_pos = vec2i_create(-10, -10);
    arena_fx_rect r;
    CU_ASSERT_TRUE_FATAL(arena_fx_object_rect(o, &r));
    CU_ASSERT_DOUBLE_EQUAL(r.x, 90.0, 1e-4);
    CU_ASSERT_DOUBLE_EQUAL(r.y, 140.0, 1e-4);
    CU_ASSERT_DOUBLE_EQUAL(r.w, 20.0, 1e-4);
    CU_ASSERT_DOUBLE_EQUAL(r.h, 10.0, 1e-4);
    o->direction = OBJECT_FACE_LEFT; // mirrored around pos.x
    CU_ASSERT_TRUE(arena_fx_object_rect(o, &r));
    CU_ASSERT_DOUBLE_EQUAL(r.x, 90.0, 1e-4);
    o->sprite_pos = vec2i_create(0, -10);
    CU_ASSERT_TRUE(arena_fx_object_rect(o, &r));
    CU_ASSERT_DOUBLE_EQUAL(r.x, 80.0, 1e-4);
    o->surface = NULL;
    CU_ASSERT_FALSE(arena_fx_object_rect(o, &r));
}

// A hazard glows and lights up where it is drawn; other objects do not.
static void test_hazard_glow_and_light(void) {
    setup(SCENE_ARENA3);
    add_object(60, 100, false);
    CU_ASSERT_EQUAL(arena_fx_lights(&snap, 10.0f, ARENA_FX_HIGH, lights, VIDEO_MAX_LIGHTS), 0);
    arena_fx_rect rects[4];
    CU_ASSERT_EQUAL(arena_fx_hazards(&snap, rects, 4), 0);
    const int without = arena_fx_build(&snap, 10.0f, ARENA_FX_HIGH, first, EFFECTS_MAX_PARTICLES);

    add_object(200, 120, true);
    CU_ASSERT_EQUAL(arena_fx_hazards(&snap, rects, 4), 1);
    CU_ASSERT_EQUAL_FATAL(arena_fx_lights(&snap, 10.0f, ARENA_FX_HIGH, lights, VIDEO_MAX_LIGHTS), 1);
    CU_ASSERT_DOUBLE_EQUAL(lights[0].x, 210.0, 1e-4); // the middle of its test_sprite
    CU_ASSERT_DOUBLE_EQUAL(lights[0].y, 125.0, 1e-4);
    CU_ASSERT_TRUE(lights[0].r > 0.0f && lights[0].radius > 0.0f);
    const int with = arena_fx_build(&snap, 10.0f, ARENA_FX_HIGH, first, EFFECTS_MAX_PARTICLES);
    CU_ASSERT_TRUE(with > without);
    // The glow is the first particle of the hazard, at its middle
    bool glow = false;
    for(int i = without; i < with; i++) {
        glow = glow || (fabsf(first[i].x - 210.0f) < 1e-3f && fabsf(first[i].y - 125.0f) < 1e-3f &&
                        first[i].shape == (float)VIDEO_PARTICLE_GLOW);
    }
    CU_ASSERT_TRUE(glow);

    // Invisible hazards and ambience OFF: nothing
    snap.objects[1].opacity = 0;
    CU_ASSERT_EQUAL(arena_fx_lights(&snap, 10.0f, ARENA_FX_HIGH, lights, VIDEO_MAX_LIGHTS), 0);
    snap.objects[1].opacity = 255;
    CU_ASSERT_EQUAL(arena_fx_lights(&snap, 10.0f, ARENA_FX_OFF, lights, VIDEO_MAX_LIGHTS), 0);
    CU_ASSERT_EQUAL(arena_fx_lights(&snap, 10.0f, ARENA_FX_HIGH, lights, 0), 0);
}

void arena_fx_test_suite(CU_pSuite suite) {
    ADD_TEST("Test arena ambience is a function of the time", test_ambience_is_a_function_of_time);
    ADD_TEST("Test arena ambience levels", test_ambience_levels);
    ADD_TEST("Test arena ambience particles stay sane", test_ambience_particles_are_sane);
    ADD_TEST("Test where objects are drawn", test_object_rect);
    ADD_TEST("Test hazards glow and light up where they are drawn", test_hazard_glow_and_light);
}
