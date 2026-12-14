#include "common.h"
#include "game/presentation/interpolation.h"
#include "utils/fixedpt.h"
#include "video/enums.h"

#include <stddef.h>
#include <string.h>

// Snapshots are large: keep them out of the stack.
static render_snapshot previous;
static render_snapshot current;
static render_snapshot out;
static const surface *const SOME_SURFACE = (const surface *)&previous; // never dereferenced

static void add_object(render_snapshot *s, uint32_t id, int x, int y) {
    snap_object *obj = &s->objects[s->count++];
    memset(obj, 0, sizeof(*obj));
    obj->object_id = id;
    obj->layer = SNAP_LAYER_MIDDLE;
    obj->player_id = -1;
    obj->pos = vec2pt_create(fixedpt_fromint(x), fixedpt_fromint(y));
    obj->surface = s == &current ? SOME_SURFACE : NULL;
    obj->anchor = VIDEO_ANCHOR_PLAYFIELD;
}

// Two ticks of the same scene: object 1 moves 10 units right and 4 up, object 2 stands still.
static void setup(void) {
    memset(&previous, 0, sizeof(previous));
    memset(&current, 0, sizeof(current));
    previous.tick = 100;
    current.tick = 101;
    previous.scene_id = current.scene_id = 3;
    add_object(&previous, 1, 100, 150);
    add_object(&previous, 2, 200, 190);
    add_object(&current, 2, 200, 190);
    add_object(&current, 1, 110, 146);
    current.shake_x = 2;
}

static int x_of(const render_snapshot *s, int i) {
    return fixedpt_toint(s->objects[i].pos.x);
}

static int y_of(const render_snapshot *s, int i) {
    return fixedpt_toint(s->objects[i].pos.y);
}

static void test_halfway(void) {
    setup();
    interp_stats stats = {0};
    render_snapshot_interpolate(&previous, &current, 0.5f, &out, &stats);
    CU_ASSERT_EQUAL(out.count, 2);
    // Order, surfaces and everything else come from the current tick.
    CU_ASSERT_EQUAL(out.objects[0].object_id, 2);
    CU_ASSERT_EQUAL(out.objects[1].object_id, 1);
    CU_ASSERT_PTR_EQUAL(out.objects[1].surface, SOME_SURFACE);
    CU_ASSERT_EQUAL(out.shake_x, 2);
    CU_ASSERT_EQUAL(out.tick, 101);
    CU_ASSERT_EQUAL(x_of(&out, 0), 200);
    CU_ASSERT_EQUAL(y_of(&out, 0), 190);
    CU_ASSERT_EQUAL(x_of(&out, 1), 105);
    CU_ASSERT_EQUAL(y_of(&out, 1), 148);
    CU_ASSERT_EQUAL(stats.frames, 1);
    CU_ASSERT_EQUAL(stats.moved, 2);
    CU_ASSERT_EQUAL(stats.new_objects, 0);
    CU_ASSERT_EQUAL(stats.teleports, 0);
}

static void test_ends(void) {
    setup();
    render_snapshot_interpolate(&previous, &current, 0.0f, &out, NULL);
    CU_ASSERT_EQUAL(x_of(&out, 1), 100);
    CU_ASSERT_EQUAL(y_of(&out, 1), 150);
    CU_ASSERT_PTR_EQUAL(out.objects[1].surface, SOME_SURFACE);

    // 1 is the current tick exactly, byte for byte
    render_snapshot_interpolate(&previous, &current, 1.0f, &out, NULL);
    CU_ASSERT_EQUAL(memcmp(&out, &current, offsetof(render_snapshot, objects) + 2 * sizeof(snap_object)), 0);

    // Out of range is clamped
    render_snapshot_interpolate(&previous, &current, -3.0f, &out, NULL);
    CU_ASSERT_EQUAL(x_of(&out, 1), 100);
}

static void test_fraction_of_a_unit(void) {
    setup();
    // A quarter of the way: 10 units becomes 2.5, kept in fixed point.
    render_snapshot_interpolate(&previous, &current, 0.25f, &out, NULL);
    CU_ASSERT_EQUAL(out.objects[1].pos.x, fixedpt_fromint(100) + fixedpt_fromint(10) / 4);
    CU_ASSERT_EQUAL(out.objects[1].pos.y, fixedpt_fromint(150) - fixedpt_fromint(1));
}

static void test_new_object(void) {
    setup();
    add_object(&current, 7, 50, 60);
    interp_stats stats = {0};
    render_snapshot_interpolate(&previous, &current, 0.5f, &out, &stats);
    CU_ASSERT_EQUAL(x_of(&out, 2), 50);
    CU_ASSERT_EQUAL(y_of(&out, 2), 60);
    CU_ASSERT_EQUAL(stats.new_objects, 1);
    CU_ASSERT_EQUAL(stats.moved, 2);
}

static void test_teleport(void) {
    setup();
    add_object(&previous, 8, 20, 100);
    add_object(&current, 8, 20 + INTERP_TELEPORT_UNITS + 1, 100); // a jump
    add_object(&previous, 9, 20, 100);
    add_object(&current, 9, 20, 100 - INTERP_TELEPORT_UNITS); // the longest move that is still drawn in between
    interp_stats stats = {0};
    render_snapshot_interpolate(&previous, &current, 0.5f, &out, &stats);
    CU_ASSERT_EQUAL(x_of(&out, 2), 20 + INTERP_TELEPORT_UNITS + 1);
    CU_ASSERT_EQUAL(y_of(&out, 3), 100 - INTERP_TELEPORT_UNITS / 2);
    CU_ASSERT_EQUAL(stats.teleports, 1);
    CU_ASSERT_EQUAL(stats.moved, 3);
}

static void test_hud_stays(void) {
    setup();
    current.objects[1].anchor = VIDEO_ANCHOR_LEFT;
    render_snapshot_interpolate(&previous, &current, 0.5f, &out, NULL);
    CU_ASSERT_EQUAL(x_of(&out, 1), 110);
}

static void test_no_interpolation_across(void) {
    interp_stats stats = {0};

    setup();
    current.scene_id = 4; // scene change
    CU_ASSERT_FALSE(render_snapshot_can_interpolate(&previous, &current));
    render_snapshot_interpolate(&previous, &current, 0.5f, &out, &stats);
    CU_ASSERT_EQUAL(x_of(&out, 1), 110);

    setup();
    current.tick = 50; // rewind, or a new match
    CU_ASSERT_FALSE(render_snapshot_can_interpolate(&previous, &current));
    render_snapshot_interpolate(&previous, &current, 0.5f, &out, &stats);
    CU_ASSERT_EQUAL(x_of(&out, 1), 110);

    setup();
    current.tick = 103; // ticks were skipped
    CU_ASSERT_FALSE(render_snapshot_can_interpolate(&previous, &current));

    setup();
    previous.count = 0; // nothing drawn before
    CU_ASSERT_FALSE(render_snapshot_can_interpolate(&previous, &current));

    CU_ASSERT_EQUAL(stats.reset_frames, 2);
    CU_ASSERT_EQUAL(stats.frames, 0);

    setup();
    current.tick = previous.tick; // hit pause repeats a tick number
    CU_ASSERT_TRUE(render_snapshot_can_interpolate(&previous, &current));
}

static void test_many_objects(void) {
    // A full snapshot, in reverse order between the ticks: every object still finds itself.
    memset(&previous, 0, sizeof(previous));
    memset(&current, 0, sizeof(current));
    previous.tick = 7;
    current.tick = 8;
    for(int i = 0; i < SNAP_MAX_OBJECTS; i++) {
        add_object(&previous, (uint32_t)(i * 4096 + 5), i % 300, 10);
        add_object(&current, (uint32_t)((SNAP_MAX_OBJECTS - 1 - i) * 4096 + 5), (SNAP_MAX_OBJECTS - 1 - i) % 300 + 2,
                   10);
    }
    interp_stats stats = {0};
    render_snapshot_interpolate(&previous, &current, 0.5f, &out, &stats);
    CU_ASSERT_EQUAL(stats.moved, SNAP_MAX_OBJECTS);
    bool all = true;
    for(int i = 0; i < SNAP_MAX_OBJECTS; i++) {
        const int id_index = SNAP_MAX_OBJECTS - 1 - i;
        all = all && x_of(&out, i) == id_index % 300 + 1;
    }
    CU_ASSERT_TRUE(all);
}

void interpolation_test_suite(CU_pSuite suite) {
    ADD_TEST("Test interpolation halfway", test_halfway);
    ADD_TEST("Test interpolation at both ends", test_ends);
    ADD_TEST("Test interpolation keeps fractions of a unit", test_fraction_of_a_unit);
    ADD_TEST("Test interpolation of a new object", test_new_object);
    ADD_TEST("Test interpolation of a teleport", test_teleport);
    ADD_TEST("Test interpolation leaves the HUD", test_hud_stays);
    ADD_TEST("Test interpolation across scene changes and rewinds", test_no_interpolation_across);
    ADD_TEST("Test interpolation of a full snapshot", test_many_objects);
}
