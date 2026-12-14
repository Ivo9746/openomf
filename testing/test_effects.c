#include "common.h"
#include "game/presentation/effects.h"
#include "game/presentation/presentation_events.h"
#include "game/presentation/screen_shake.h"
#include "utils/random.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define SCENE 1

// Large: keep them out of the stack.
static fx_particle first[EFFECTS_MAX_PARTICLES];
static fx_particle second[EFFECTS_MAX_PARTICLES];
static render_snapshot shake_previous;
static render_snapshot shake_current;

static void push(presentation_event_type type, uint32_t tick, uint8_t player, bool replayed) {
    presentation_event ev = {0};
    ev.type = type;
    ev.tick = tick;
    ev.player_id = player;
    ev.pos = vec2i_create(160, 120);
    ev.direction = 1;
    ev.replayed = replayed;
    presentation_events_push(&ev);
}

static effects_stats stats_since(const effects_stats *before) {
    const effects_stats *now = effects_get_stats();
    effects_stats d = {now->bursts - before->bursts, now->late - before->late, now->matched - before->matched,
                       now->cancelled - before->cancelled, now->dropped - before->dropped};
    return d;
}

static void test_hit_starts_burst(void) {
    effects_reset();
    push(PRESENTATION_EVENT_HIT, 10, 0, false);
    effects_update(11, SCENE, false);
    CU_ASSERT_EQUAL(effects_active_bursts(), 1);
    const int n = effects_build(10.5f, first, EFFECTS_MAX_PARTICLES);
    CU_ASSERT_TRUE(n > 10);
    bool sane = true;
    for(int i = 0; i < n; i++) {
        sane = sane && isfinite(first[i].x) && isfinite(first[i].y) && fabsf(first[i].x - 160.0f) < 60.0f &&
               fabsf(first[i].y - 120.0f) < 60.0f && first[i].size > 0.0f;
    }
    CU_ASSERT_TRUE(sane);
    // Before its tick nothing is drawn, and long after it neither
    CU_ASSERT_EQUAL(effects_build(9.5f, first, EFFECTS_MAX_PARTICLES), 0);
    CU_ASSERT_EQUAL(effects_build(200.0f, first, EFFECTS_MAX_PARTICLES), 0);
}

// Particles are a function of the burst and the time only: no state from one frame to the next.
static void test_deterministic(void) {
    effects_reset();
    push(PRESENTATION_EVENT_DEFEAT, 10, 1, false);
    effects_update(11, SCENE, false);
    const int n = effects_build(14.25f, first, EFFECTS_MAX_PARTICLES);
    effects_build(11.0f, second, EFFECTS_MAX_PARTICLES);
    effects_build(30.0f, second, EFFECTS_MAX_PARTICLES);
    CU_ASSERT_EQUAL(effects_build(14.25f, second, EFFECTS_MAX_PARTICLES), n);
    CU_ASSERT_EQUAL(memcmp(first, second, (size_t)n * sizeof(fx_particle)), 0);

    // The same event in another run looks the same
    effects_reset();
    push(PRESENTATION_EVENT_DEFEAT, 10, 1, false);
    effects_update(11, SCENE, false);
    CU_ASSERT_EQUAL(effects_build(14.25f, second, EFFECTS_MAX_PARTICLES), n);
    CU_ASSERT_EQUAL(memcmp(first, second, (size_t)n * sizeof(fx_particle)), 0);
}

// Sparks fly away from the other HAR: behind the HAR that was hit, against its facing.
static void test_direction(void) {
    effects_reset();
    push(PRESENTATION_EVENT_BLOCK, 10, 0, false); // faces right (direction 1): sparks go left
    effects_update(11, SCENE, false);
    const int n = effects_build(13.0f, first, EFFECTS_MAX_PARTICLES);
    float sum = 0.0f;
    for(int i = 0; i < n; i++) {
        sum += first[i].x - 160.0f;
    }
    CU_ASSERT_TRUE(n > 0 && sum < 0.0f);
}

static void test_rewind_no_duplicate(void) {
    effects_reset();
    const effects_stats before = *effects_get_stats();
    push(PRESENTATION_EVENT_HIT, 10, 0, false);
    effects_update(11, SCENE, true);
    const int n = effects_build(12.0f, first, EFFECTS_MAX_PARTICLES);

    presentation_events_rewind(8);
    push(PRESENTATION_EVENT_HIT, 10, 0, true);
    effects_update(12, SCENE, true);
    const effects_stats d = stats_since(&before);
    CU_ASSERT_EQUAL(d.bursts, 1);
    CU_ASSERT_EQUAL(d.matched, 1);
    CU_ASSERT_EQUAL(d.cancelled, 0);
    CU_ASSERT_EQUAL(effects_active_bursts(), 1);
    CU_ASSERT_EQUAL(effects_build(12.0f, second, EFFECTS_MAX_PARTICLES), n);
    CU_ASSERT_EQUAL(memcmp(first, second, (size_t)n * sizeof(fx_particle)), 0);
}

static void test_rewind_cancels(void) {
    effects_reset();
    const effects_stats before = *effects_get_stats();
    push(PRESENTATION_EVENT_HIT, 10, 0, false);
    effects_update(11, SCENE, false);
    presentation_events_rewind(8);
    effects_update(9, SCENE, false); // the simulation is back at tick 9: tick 10 may still come
    CU_ASSERT_EQUAL(effects_active_bursts(), 1);
    effects_update(11, SCENE, false); // past tick 10 without the hit: it didn't happen
    CU_ASSERT_EQUAL(effects_active_bursts(), 0);
    CU_ASSERT_EQUAL(stats_since(&before).cancelled, 1);
}

// An event that only happens after a rollback starts late, as far along as it would have been.
static void test_rewind_late_start(void) {
    effects_reset();
    push(PRESENTATION_EVENT_BLOCK, 9, 1, false);
    effects_update(10, SCENE, false);
    const int n = effects_build(12.5f, first, EFFECTS_MAX_PARTICLES);

    effects_reset();
    const effects_stats before = *effects_get_stats();
    push(PRESENTATION_EVENT_HIT, 10, 0, false);
    effects_update(11, SCENE, false);
    presentation_events_rewind(8);
    push(PRESENTATION_EVENT_BLOCK, 9, 1, true);
    effects_update(12, SCENE, false);
    const effects_stats d = stats_since(&before);
    CU_ASSERT_EQUAL(d.late, 1);
    CU_ASSERT_EQUAL(d.cancelled, 1); // the hit at tick 10
    CU_ASSERT_EQUAL(effects_build(12.5f, second, EFFECTS_MAX_PARTICLES), n);
    CU_ASSERT_EQUAL(memcmp(first, second, (size_t)n * sizeof(fx_particle)), 0);
}

// Two hits in one tick are two effects; after a rollback with only one of them, one is cancelled.
static void test_same_tick_events(void) {
    effects_reset();
    const effects_stats before = *effects_get_stats();
    push(PRESENTATION_EVENT_HIT, 10, 0, false);
    push(PRESENTATION_EVENT_HIT, 10, 0, false);
    effects_update(11, SCENE, false);
    CU_ASSERT_EQUAL(effects_active_bursts(), 2);
    presentation_events_rewind(10);
    push(PRESENTATION_EVENT_HIT, 10, 0, true);
    effects_update(11, SCENE, false);
    CU_ASSERT_EQUAL(effects_active_bursts(), 1);
    const effects_stats d = stats_since(&before);
    CU_ASSERT_EQUAL(d.matched, 1);
    CU_ASSERT_EQUAL(d.cancelled, 1);
}

static void test_scene_change_and_new_state(void) {
    effects_reset();
    push(PRESENTATION_EVENT_HIT, 10, 0, false);
    effects_update(11, SCENE, false);
    effects_update(12, SCENE + 1, false);
    CU_ASSERT_EQUAL(effects_active_bursts(), 0);

    // The next REC: the tick starts again without a rewind
    effects_reset();
    push(PRESENTATION_EVENT_HIT, 300, 0, false);
    effects_update(301, SCENE, false);
    effects_update(2, SCENE, false);
    CU_ASSERT_EQUAL(effects_active_bursts(), 0);
}

static void test_repeating_wall_events(void) {
    effects_reset();
    for(uint32_t tick = 10; tick < 18; tick++) {
        push(PRESENTATION_EVENT_WALL, tick, 0, false);
        effects_update(tick + 1, SCENE, false);
    }
    CU_ASSERT_EQUAL(effects_active_bursts(), 1);
    push(PRESENTATION_EVENT_WALL, 18, 0, false);
    effects_update(19, SCENE, false);
    CU_ASSERT_EQUAL(effects_active_bursts(), 2);
    push(PRESENTATION_EVENT_WALL, 19, 1, false); // the other HAR
    effects_update(20, SCENE, false);
    CU_ASSERT_EQUAL(effects_active_bursts(), 3);
}

static void test_particle_limit(void) {
    effects_reset();
    const effects_stats before = *effects_get_stats();
    for(uint8_t i = 0; i < 60; i++) {
        push(PRESENTATION_EVENT_DESTRUCTION, 10, i % 2, false);
    }
    effects_update(11, SCENE, false);
    CU_ASSERT_EQUAL(effects_build(10.5f, first, EFFECTS_MAX_PARTICLES), EFFECTS_MAX_PARTICLES);
    CU_ASSERT_TRUE(stats_since(&before).dropped > 0);
    CU_ASSERT_TRUE(effects_active_bursts() <= EFFECTS_MAX_BURSTS);
}

// Effects never draw from the simulation's random numbers.
static void test_simulation_random_untouched(void) {
    rand_seed(1234);
    effects_reset();
    push(PRESENTATION_EVENT_DESTRUCTION, 10, 0, false);
    effects_update(11, SCENE, false);
    effects_build(20.0f, first, EFFECTS_MAX_PARTICLES);
    CU_ASSERT_EQUAL(rand_get_seed(), 1234);
}

static void shake_setup(int previous_h, int current_h) {
    memset(&shake_previous, 0, offsetof(render_snapshot, objects));
    memset(&shake_current, 0, offsetof(render_snapshot, objects));
    shake_previous.tick = 50;
    shake_current.tick = 51;
    shake_previous.count = 1; // only a snapshot with objects can be interpolated from
    shake_previous.scene_id = shake_current.scene_id = SCENE;
    shake_previous.shake_h = previous_h;
    shake_current.shake_h = current_h;
    shake_current.shake_x = (int)screen_shake_curve((float)current_h); // what the simulation computed
}

static void test_screen_shake(void) {
    float x, y;
    shake_setup(12, 11);
    screen_shake_offset(&shake_previous, &shake_current, 0.5f, SCREEN_SHAKE_CLASSIC, &x, &y);
    CU_ASSERT_EQUAL(x, (float)shake_current.shake_x);
    // Smooth: the original curve at the counter between the two ticks
    screen_shake_offset(&shake_previous, &shake_current, 1.0f, SCREEN_SHAKE_SMOOTH, &x, &y);
    CU_ASSERT_DOUBLE_EQUAL(x, screen_shake_curve(11.0f), 0.0001);
    CU_ASSERT_TRUE(fabsf(x - (float)shake_current.shake_x) < 1.0f);
    screen_shake_offset(&shake_previous, &shake_current, 0.5f, SCREEN_SHAKE_SMOOTH, &x, &y);
    CU_ASSERT_DOUBLE_EQUAL(x, screen_shake_curve(11.5f), 0.0001);
    CU_ASSERT_DOUBLE_EQUAL(y, 0.0, 0.0001);
    float reduced;
    screen_shake_offset(&shake_previous, &shake_current, 0.5f, SCREEN_SHAKE_REDUCED, &reduced, &y);
    CU_ASSERT_DOUBLE_EQUAL(reduced, x * 0.5f, 0.0001);
    screen_shake_offset(&shake_previous, &shake_current, 0.5f, SCREEN_SHAKE_OFF, &x, &y);
    CU_ASSERT_EQUAL(x, 0.0f);
    // A shake that starts in this tick counts down from one more
    shake_setup(0, 20);
    screen_shake_offset(&shake_previous, &shake_current, 0.25f, SCREEN_SHAKE_SMOOTH, &x, &y);
    CU_ASSERT_DOUBLE_EQUAL(x, screen_shake_curve(20.75f), 0.0001);
    // No previous tick to go from: the current one
    screen_shake_offset(NULL, &shake_current, 0.25f, SCREEN_SHAKE_SMOOTH, &x, &y);
    CU_ASSERT_DOUBLE_EQUAL(x, screen_shake_curve(20.0f), 0.0001);
    CU_ASSERT_EQUAL(screen_shake_curve(0.0f), 0.0f);
}

void effects_test_suite(CU_pSuite suite) {
    ADD_TEST("Test effects: a hit starts a burst", test_hit_starts_burst);
    ADD_TEST("Test effects are a function of time", test_deterministic);
    ADD_TEST("Test effects fly away from the other HAR", test_direction);
    ADD_TEST("Test effects after a rollback: no duplicates", test_rewind_no_duplicate);
    ADD_TEST("Test effects after a rollback: undone events end", test_rewind_cancels);
    ADD_TEST("Test effects after a rollback: new events start late", test_rewind_late_start);
    ADD_TEST("Test effects of events in the same tick", test_same_tick_events);
    ADD_TEST("Test effects end with the scene or game state", test_scene_change_and_new_state);
    ADD_TEST("Test effects of repeating wall events", test_repeating_wall_events);
    ADD_TEST("Test effects particle limit", test_particle_limit);
    ADD_TEST("Test effects leave the simulation's random numbers", test_simulation_random_untouched);
    ADD_TEST("Test screen shake v2", test_screen_shake);
}
