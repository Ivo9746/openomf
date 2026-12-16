#include "common.h"
#include "game/utils/first_run.h"
#include "game/utils/version.h"

#include <string.h>

static void check_size(int usable_w, int usable_h, int want_w, int want_h) {
    int w = 0, h = 0;
    first_run_window_size(usable_w, usable_h, &w, &h);
    CU_ASSERT_EQUAL(w, want_w);
    CU_ASSERT_EQUAL(h, want_h);
}

static void test_window_size(void) {
    check_size(1366, 728, 640, 400);    // 1366x768 laptop: 2x needs 840 rows with the title bar
    check_size(1920, 1032, 1280, 800);  // 1080p, taskbar at the bottom
    check_size(1920, 1080, 1280, 800);  // 1080p without taskbar: 3x is 1200 rows
    check_size(2560, 1392, 1920, 1200); // 1440p
    check_size(3840, 2112, 3200, 2000); // 4K
    check_size(3440, 1400, 1920, 1200); // 21:9 ultrawide: limited by the height
    check_size(1280, 840, 1280, 800);   // exactly 2x with the title bar
    check_size(1279, 840, 640, 400);    // one pixel too narrow for 2x
    check_size(0, 0, 640, 400);         // unknown display
    check_size(320, 200, 640, 400);     // smaller than the original window: never below 640x400
}

static void test_apply(void) {
    settings s;
    memset(&s, 0, sizeof(s));
    strcpy(s.video.renderer, "OpenGL3");
    s.video.screen_w = 640;
    s.video.screen_h = 400;
    s.video.fullscreen = 0;
    s.video.widescreen = 0;
    s.video.particles = 1;

    first_run_apply(&s, 2560, 1392);
    CU_ASSERT_STRING_EQUAL(s.video.renderer, FIRST_RUN_RENDERER);
    CU_ASSERT_EQUAL(s.video.screen_w, 1920);
    CU_ASSERT_EQUAL(s.video.screen_h, 1200);
    // Everything else keeps its default
    CU_ASSERT_EQUAL(s.video.fullscreen, 0);
    CU_ASSERT_EQUAL(s.video.widescreen, 0);
    CU_ASSERT_EQUAL(s.video.particles, 1);

    // Display size unknown: the window keeps its default size, the renderer is still the HD one
    memset(&s, 0, sizeof(s));
    s.video.screen_w = 640;
    s.video.screen_h = 400;
    first_run_apply(&s, 0, 0);
    CU_ASSERT_STRING_EQUAL(s.video.renderer, FIRST_RUN_RENDERER);
    CU_ASSERT_EQUAL(s.video.screen_w, 640);
    CU_ASSERT_EQUAL(s.video.screen_h, 400);
}

static void test_renderer_names_fit(void) {
    settings s;
    CU_ASSERT_TRUE(strlen(FIRST_RUN_RENDERER) < sizeof(s.video.renderer));
    CU_ASSERT_TRUE(strlen(FIRST_RUN_FALLBACK_RENDERER) < sizeof(s.video.renderer));
}

static void test_hd_edition(void) {
    const char *edition = get_hd_edition_string();
    CU_ASSERT_PTR_NOT_NULL_FATAL(edition);
    CU_ASSERT_TRUE(strlen(edition) > 0);
}

void first_run_test_suite(CU_pSuite suite) {
    ADD_TEST("Test first start window size", test_window_size);
    ADD_TEST("Test first start settings", test_apply);
    ADD_TEST("Test first start renderer names fit the settings", test_renderer_names_fit);
    ADD_TEST("Test HD build name", test_hd_edition);
}
