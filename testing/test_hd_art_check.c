#include "common.h"
#include "resources/hd_art_check.h"

#include <stdlib.h>
#include <string.h>

#define OW 16
#define OH 14

// An original frame: a robot-like shape (body, an arm to the right, legs), not symmetric
static uint8_t original[OW * OH];

static void make_original(void) {
    memset(original, 0, sizeof(original));
    for(int y = 1; y < 9; y++) {
        for(int x = 4; x < 10; x++) {
            original[y * OW + x] = 20; // body
        }
    }
    for(int x = 10; x < 15; x++) {
        original[3 * OW + x] = original[4 * OW + x] = 30; // arm
    }
    for(int y = 9; y < 13; y++) {
        original[y * OW + 4] = original[y * OW + 5] = 40; // legs
        original[y * OW + 8] = original[y * OW + 9] = 40;
    }
}

// Art for the original at the geometry's scale and bleed, moved by (ox, oy) texels; with extra_w > 0, a cape of that
// many original pixels below the arm, beyond the outline on purpose.
static uint8_t *make_art(const hd_art_geometry *g, int ox, int oy, int extra_w) {
    const int aw = hd_art_width(g), ah = hd_art_height(g);
    uint8_t *rgba = calloc((size_t)aw * (size_t)ah, 4);
    for(int ty = 0; ty < ah; ty++) {
        for(int tx = 0; tx < aw; tx++) {
            const int sx = tx - ox, sy = ty - oy;
            const int px = (sx < 0 ? -1 : sx / g->scale) - g->bleed[0];
            const int py = (sy < 0 ? -1 : sy / g->scale) - g->bleed[1];
            bool on = px >= 0 && py >= 0 && px < g->w && py < g->h && original[py * g->w + px] != 0;
            on = on || (extra_w > 0 && py >= 5 && py < 9 && px >= 10 && px < 10 + extra_w && px < g->w);
            if(on) {
                uint8_t *p = &rgba[((size_t)ty * (size_t)aw + (size_t)tx) * 4];
                p[0] = p[1] = p[2] = 200;
                p[3] = 255;
            }
        }
    }
    return rgba;
}

static void test_same_silhouette(void) {
    make_original();
    for(int scale = 1; scale <= 6; scale++) {
        hd_art_geometry g = {
            OW, OH, scale, {0, 0, 0, 0}
        };
        uint8_t *art = make_art(&g, 0, 0, 0);
        CU_ASSERT_EQUAL(hd_art_silhouette_difference(&g, original, art), 0.0);
        hd_art_anchor a;
        hd_art_find_anchor(&g, original, art, &a);
        CU_ASSERT_FALSE(a.clear);
        CU_ASSERT_EQUAL(a.dx2, 0);
        CU_ASSERT_EQUAL(a.dy2, 0);
        CU_ASSERT_EQUAL(a.mismatch, 0.0);
        free(art);
    }
    // With bleed: the art is larger, the original sits inside it
    hd_art_geometry g = {
        OW, OH, 4, {2, 1, 3, 0}
    };
    CU_ASSERT_EQUAL(hd_art_width(&g), (OW + 5) * 4);
    CU_ASSERT_EQUAL(hd_art_height(&g), (OH + 1) * 4);
    uint8_t *art = make_art(&g, 0, 0, 0);
    CU_ASSERT_EQUAL(hd_art_silhouette_difference(&g, original, art), 0.0);
    hd_art_anchor a;
    hd_art_find_anchor(&g, original, art, &a);
    CU_ASSERT_FALSE(a.clear);
    free(art);
}

static void test_shifted_art(void) {
    make_original();
    hd_art_geometry g = {
        OW, OH, 4, {1, 1, 1, 1}
    };
    hd_art_anchor a;
    // One original pixel to the right
    uint8_t *art = make_art(&g, 4, 0, 0);
    CU_ASSERT_TRUE(hd_art_silhouette_difference(&g, original, art) > 0.0);
    hd_art_find_anchor(&g, original, art, &a);
    CU_ASSERT_TRUE(a.clear);
    CU_ASSERT_EQUAL(a.dx2, 2);
    CU_ASSERT_EQUAL(a.dy2, 0);
    CU_ASSERT_TRUE(a.best < a.mismatch);
    free(art);
    // Half a pixel down
    art = make_art(&g, 0, 2, 0);
    hd_art_find_anchor(&g, original, art, &a);
    CU_ASSERT_TRUE(a.clear);
    CU_ASSERT_EQUAL(a.dx2, 0);
    CU_ASSERT_EQUAL(a.dy2, 1);
    free(art);
    // Two and a half pixels left and one up
    art = make_art(&g, -10, -4, 0);
    hd_art_find_anchor(&g, original, art, &a);
    CU_ASSERT_TRUE(a.clear);
    CU_ASSERT_EQUAL(a.dx2, -5);
    CU_ASSERT_EQUAL(a.dy2, -2);
    CU_ASSERT_EQUAL(a.best, 0.0);
    free(art);
    // At scale 3, one pixel up (3 texels)
    hd_art_geometry g3 = {
        OW, OH, 3, {0, 2, 0, 0}
    };
    art = make_art(&g3, 0, -3, 0);
    hd_art_find_anchor(&g3, original, art, &a);
    CU_ASSERT_TRUE(a.clear);
    CU_ASSERT_EQUAL(a.dx2, 0);
    CU_ASSERT_EQUAL(a.dy2, -2);
    free(art);
}

static void test_art_beyond_the_outline(void) {
    make_original();
    hd_art_geometry g = {
        OW, OH, 4, {0, 0, 0, 0}
    };
    // A cape over the arm's side: more art than original, but in place
    uint8_t *art = make_art(&g, 0, 0, 6);
    const double diff = hd_art_silhouette_difference(&g, original, art);
    CU_ASSERT_TRUE(diff > 0.0);
    hd_art_anchor a;
    hd_art_find_anchor(&g, original, art, &a);
    CU_ASSERT_FALSE(a.clear);
    CU_ASSERT_EQUAL(a.dx2, 0);
    CU_ASSERT_EQUAL(a.dy2, 0);
    CU_ASSERT_TRUE(a.mismatch > 0.0);
    free(art);
    // Empty art: everything differs, and no shift helps
    uint8_t *empty = calloc((size_t)hd_art_width(&g) * (size_t)hd_art_height(&g), 4);
    CU_ASSERT_EQUAL(hd_art_silhouette_difference(&g, original, empty), 1.0);
    hd_art_find_anchor(&g, original, empty, &a);
    CU_ASSERT_FALSE(a.clear);
    free(empty);
}

static void test_coverage(void) {
    make_original();
    hd_art_geometry g = {
        OW, OH, 2, {0, 0, 0, 0}
    };
    uint8_t *art = make_art(&g, 0, 0, 0);
    // Half covered blocks count; less than half do not
    const int aw = hd_art_width(&g);
    art[((size_t)0 * aw + 0) * 4 + 3] = 255;
    art[((size_t)1 * aw + 0) * 4 + 3] = 255; // pixel (0, 0): 2 of 4 texels
    art[((size_t)0 * aw + 2) * 4 + 3] = 255; // pixel (1, 0): 1 of 4
    bool cov[OW * OH];
    hd_art_coverage(&g, art, cov);
    CU_ASSERT_TRUE(cov[0]);
    CU_ASSERT_FALSE(cov[1]);
    CU_ASSERT_TRUE(cov[1 * OW + 4]);
    CU_ASSERT_FALSE(cov[13 * OW + 0]);
    free(art);
}

static void test_normals(void) {
    // flat, tilted, zero, pointing away, and a transparent texel with garbage
    const uint8_t normal[5 * 4] = {128, 128, 255, 255, 200, 128, 230, 255, 128, 128,
                                   128, 255, 128, 128, 0,   255, 0,   0,   0,   0};
    const uint8_t rgba[5 * 4] = {9, 9, 9, 255, 9, 9, 9, 255, 9, 9, 9, 255, 9, 9, 9, 200, 0, 0, 0, 0};
    hd_art_normals n;
    hd_art_check_normals(normal, rgba, 5, &n);
    CU_ASSERT_EQUAL(n.texels, 4);
    CU_ASSERT_EQUAL(n.bad, 2);
}

void hd_art_check_test_suite(CU_pSuite suite) {
    ADD_TEST("Test HD art with the original silhouette", test_same_silhouette);
    ADD_TEST("Test HD art drawn off its anchor", test_shifted_art);
    ADD_TEST("Test HD art beyond the outline", test_art_beyond_the_outline);
    ADD_TEST("Test HD art coverage", test_coverage);
    ADD_TEST("Test HD art normal maps", test_normals);
}
