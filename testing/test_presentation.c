#include "common.h"
#include "game/presentation/presentation_events.h"
#include "game/presentation/render_snapshot.h"
#include "game/protos/object.h"
#include "utils/allocator.h"
#include "utils/random.h"

#include <string.h>

static void push_event(uint32_t tick) {
    presentation_event event;
    event.type = PRESENTATION_EVENT_LAND;
    event.player_id = 1;
    event.tick = tick;
    event.pos = vec2i_create((int)tick, 2);
    presentation_events_push(&event);
}

static void test_events_in_order(void) {
    presentation_event event;
    uint32_t cursor = presentation_events_cursor();
    CU_ASSERT_FALSE(presentation_events_read(&cursor, &event));

    push_event(10);
    push_event(11);
    CU_ASSERT_TRUE_FATAL(presentation_events_read(&cursor, &event));
    CU_ASSERT_EQUAL(event.tick, 10);
    CU_ASSERT_EQUAL(event.type, PRESENTATION_EVENT_LAND);
    CU_ASSERT_EQUAL(event.player_id, 1);
    CU_ASSERT_EQUAL(event.pos.x, 10);
    CU_ASSERT_TRUE_FATAL(presentation_events_read(&cursor, &event));
    CU_ASSERT_EQUAL(event.tick, 11);
    CU_ASSERT_FALSE(presentation_events_read(&cursor, &event));
}

static void test_events_readers_are_independent(void) {
    presentation_event event;
    uint32_t a = presentation_events_cursor();
    uint32_t b = a;
    push_event(20);
    CU_ASSERT_TRUE(presentation_events_read(&a, &event));
    CU_ASSERT_FALSE(presentation_events_read(&a, &event));
    CU_ASSERT_TRUE_FATAL(presentation_events_read(&b, &event));
    CU_ASSERT_EQUAL(event.tick, 20);
}

static void test_events_slow_reader_loses_oldest(void) {
    presentation_event event;
    uint32_t cursor = presentation_events_cursor();
    for(uint32_t i = 0; i < PRESENTATION_EVENT_CAPACITY + 3; i++) {
        push_event(i);
    }
    uint32_t count = 0;
    while(presentation_events_read(&cursor, &event)) {
        CU_ASSERT_EQUAL(event.tick, count + 3);
        count++;
    }
    CU_ASSERT_EQUAL(count, PRESENTATION_EVENT_CAPACITY);
}

static void test_event_names(void) {
    for(int i = 0; i < PRESENTATION_EVENT_TYPE_COUNT; i++) {
        const char *name = presentation_event_name((presentation_event_type)i);
        CU_ASSERT_PTR_NOT_NULL_FATAL(name);
        CU_ASSERT_STRING_NOT_EQUAL(name, "unknown");
    }
    CU_ASSERT_STRING_EQUAL(presentation_event_name(PRESENTATION_EVENT_DESTRUCTION), "destruction");
}

static void test_random_leaves_simulation_alone(void) {
    const uint32_t simulation = rand_get_seed();
    const uint32_t effects = random_get_seed(presentation_random());
    random_intmax(presentation_random());
    CU_ASSERT_EQUAL(rand_get_seed(), simulation);
    CU_ASSERT_NOT_EQUAL(random_get_seed(presentation_random()), effects);
}

static void test_snapshot_object(void) {
    surface surf;
    memset(&surf, 0, sizeof(surf));
    sprite *spr = omf_calloc(1, sizeof(sprite)); // freed with the animation
    spr->pos = vec2i_create(-5, -60);
    spr->data = &surf;
    animation *ani = create_animation_from_single(spr, vec2i_create(0, 0));
    ani->id = 11;

    object obj;
    memset(&obj, 0, sizeof(obj));
    obj.id = 77;
    obj.cur_animation = ani;
    obj.cur_sprite_id = -1;
    obj.pos = vec2i_to_pt(vec2i_create(100, 190));
    obj.direction = OBJECT_FACE_LEFT;
    obj.animation_video_effects = EFFECT_SHADOW;
    obj.frame_video_effects = EFFECT_GLOW;
    obj.sprite_state.blend_start = 0;
    obj.sprite_state.blend_finish = 200;

    object before;
    memcpy(&before, &obj, sizeof(object));
    snap_object snap;
    const size_t allocations = omf_allocation_count();
    CU_ASSERT_FALSE(snap_object_from_object(&snap, &obj)); // no sprite selected
    obj.cur_sprite_id = 1;
    CU_ASSERT_FALSE(snap_object_from_object(&snap, &obj)); // sprite does not exist
    obj.cur_sprite_id = 0;
    CU_ASSERT_TRUE_FATAL(snap_object_from_object(&snap, &obj));

    CU_ASSERT_EQUAL(snap.object_id, 77);
    CU_ASSERT_PTR_EQUAL(snap.surface, &surf);
    CU_ASSERT_EQUAL(snap.anim_id, 11);
    CU_ASSERT_EQUAL(snap.sprite_pos.y, -60);
    CU_ASSERT_EQUAL(snap.pos.x, obj.pos.x);
    CU_ASSERT_EQUAL(snap.effects, EFFECT_SHADOW | EFFECT_GLOW);
    CU_ASSERT_EQUAL(snap.opacity, 200);

    // Halfway through a fade
    obj.sprite_state.duration = 10;
    obj.sprite_state.timer = 5;
    CU_ASSERT_TRUE(snap_object_from_object(&snap, &obj));
    CU_ASSERT_EQUAL(snap.opacity, 100);

    // Taking the snapshot changes nothing, and does not allocate
    obj.sprite_state.duration = 0;
    obj.sprite_state.timer = 0;
    obj.cur_sprite_id = -1;
    CU_ASSERT_EQUAL(memcmp(&before, &obj, sizeof(object)), 0);
    CU_ASSERT_EQUAL(omf_allocation_count(), allocations);

    animation_free(ani);
    omf_free(ani);
}

static void test_allocation_counter(void) {
    const size_t before = omf_allocation_count();
    void *ptr = omf_calloc(1, 16);
    CU_ASSERT_EQUAL(omf_allocation_count(), before + 1);
    ptr = omf_realloc(ptr, 32);
    CU_ASSERT_EQUAL(omf_allocation_count(), before + 2);
    omf_free(ptr);
    CU_ASSERT_EQUAL(omf_allocation_count(), before + 2);
}

void presentation_test_suite(CU_pSuite suite) {
    ADD_TEST("Test presentation events in order", test_events_in_order);
    ADD_TEST("Test presentation events readers are independent", test_events_readers_are_independent);
    ADD_TEST("Test presentation events slow reader loses oldest", test_events_slow_reader_loses_oldest);
    ADD_TEST("Test presentation event names", test_event_names);
    ADD_TEST("Test presentation random leaves simulation alone", test_random_leaves_simulation_alone);
    ADD_TEST("Test presentation snapshot object", test_snapshot_object);
    ADD_TEST("Test presentation allocation counter", test_allocation_counter);
}
