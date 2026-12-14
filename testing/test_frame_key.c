#include "common.h"
#include "formats/sprite.h"
#include "formats/vga_image.h"
#include "resources/frame_key.h"
#include "resources/sprite.h"
#include "utils/allocator.h"
#include "utils/scale2x.h"

#include <string.h>

// HD packs name art by these values: they must never change. Reference values computed independently (Perl
// Math::BigInt, FNV-1a 64 over width, height, transparent index as little-endian u32, then the pixels).
static void test_fingerprint_is_stable(void) {
    const uint8_t a[4] = {1, 2, 3, 4};
    CU_ASSERT_EQUAL(frame_fingerprint(2, 2, 0, a), 0xacea2c00852487edULL);
    const uint8_t b[3] = {0, 7, 0};
    CU_ASSERT_EQUAL(frame_fingerprint(3, 1, 0, b), 0x8145070a150a1a52ULL);

    char hex[FRAME_FINGERPRINT_HEX_SIZE];
    frame_fingerprint_hex(0x8145070a150a1a52ULL, hex);
    CU_ASSERT_STRING_EQUAL(hex, "8145070a150a1a52");
    frame_fingerprint_hex(0x1ULL, hex);
    CU_ASSERT_STRING_EQUAL(hex, "0000000000000001");
}

static void test_fingerprint_depends_on_shape_and_pixels(void) {
    const uint8_t px[6] = {1, 2, 3, 4, 5, 6};
    const uint64_t base = frame_fingerprint(3, 2, 0, px);
    CU_ASSERT_NOT_EQUAL(base, frame_fingerprint(2, 3, 0, px)); // same bytes, other shape
    CU_ASSERT_NOT_EQUAL(base, frame_fingerprint(3, 2, 255, px));
    const uint8_t other[6] = {1, 2, 3, 4, 5, 7};
    CU_ASSERT_NOT_EQUAL(base, frame_fingerprint(3, 2, 0, other));

    uint64_t step = frame_fingerprint_begin(3, 2, 0);
    for(int i = 0; i < 6; i++) {
        step = frame_fingerprint_add(step, px[i]);
    }
    CU_ASSERT_EQUAL(step, base);
}

static void test_path_keys(void) {
    frame_key key;
    char path[FRAME_KEY_PATH_SIZE];
    frame_key_set(&key, FRAME_SOURCE_AF, "fightr2.af", 12, 4, 99);
    CU_ASSERT_STRING_EQUAL(key.file, "FIGHTR2");
    CU_ASSERT_TRUE(frame_key_path(&key, path, sizeof(path)));
    CU_ASSERT_STRING_EQUAL(path, "af/FIGHTR2/move12/sprite4");
    CU_ASSERT_EQUAL(key.fingerprint, 99);

    frame_key_set(&key, FRAME_SOURCE_BK, "ARENA0", 5, 0, 0);
    CU_ASSERT_TRUE(frame_key_path(&key, path, sizeof(path)));
    CU_ASSERT_STRING_EQUAL(path, "bk/ARENA0/anim5/sprite0");

    char small[8];
    CU_ASSERT_FALSE(frame_key_path(&key, small, sizeof(small)));

    memset(&key, 0, sizeof(key));
    CU_ASSERT_FALSE(frame_key_is_set(&key));
    CU_ASSERT_FALSE(frame_key_path(&key, path, sizeof(path)));
}

// A sprite made from file data gets the fingerprint of its decoded image; a copy keeps the key
static void test_sprite_fingerprint(void) {
    sd_vga_image img;
    sd_vga_image_create(&img, 3, 2);
    const uint8_t px[6] = {0, 9, 9, 0, 9, 0};
    memcpy(img.data, px, sizeof(px));
    sd_sprite sds;
    sd_sprite_create(&sds);
    sd_sprite_vga_encode(&sds, &img);
    sd_vga_image_free(&img);

    sprite sp;
    sprite_create(&sp, &sds, 0);
    CU_ASSERT_FALSE(frame_key_is_set(&sp.key)); // keys are set by animation_create, which knows the file
    CU_ASSERT_EQUAL(sprite_original_fingerprint(&sp), frame_fingerprint(3, 2, 0, px));

    frame_key_set(&sp.key, FRAME_SOURCE_AF, "FIGHTR0", 1, 2, sprite_original_fingerprint(&sp));
    sprite *copy = sprite_copy(&sp);
    CU_ASSERT_EQUAL(copy->key.fingerprint, sp.key.fingerprint);
    CU_ASSERT_STRING_EQUAL(copy->key.file, "FIGHTR0");
    sprite_free(copy);
    omf_free(copy);
    sprite_free(&sp);
    sd_sprite_free(&sds);
}

static void test_scale2x(void) {
    // A uniform image stays uniform
    uint8_t flat[4] = {5, 5, 5, 5};
    uint8_t out[16];
    scale2x(flat, 2, 2, out);
    for(int i = 0; i < 16; i++) {
        CU_ASSERT_EQUAL(out[i], 5);
    }

    // Diagonal edge: a subpixel between two equal neighbours takes their colour
    //   0 1
    //   1 1
    const uint8_t diag[4] = {0, 1, 1, 1};
    scale2x(diag, 2, 2, out);
    // Every output index comes from the input: no new colours, no new transparency
    for(int i = 0; i < 16; i++) {
        CU_ASSERT_TRUE(out[i] == 0 || out[i] == 1);
    }
    // Pixel (0,0) = 0 with right and below 1: its top-left subpixel stays 0, its bottom-right one becomes 1
    CU_ASSERT_EQUAL(out[0], 0);
    CU_ASSERT_EQUAL(out[1 * 4 + 1], 1);
    // Pixel (1,1) = 1 with above 1 and left 1: all four subpixels 1
    CU_ASSERT_EQUAL(out[2 * 4 + 2], 1);
    CU_ASSERT_EQUAL(out[3 * 4 + 3], 1);

    // Classic case: a single-pixel staircase gets smoothed
    //   1 0 0
    //   0 1 0
    //   0 0 1
    const uint8_t stairs[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    uint8_t big[36];
    scale2x(stairs, 3, 3, big);
    // Centre pixel (1,1)=1: above 0, left 0, right 0, below 0 -> B==H, so no change: all 1
    CU_ASSERT_EQUAL(big[2 * 6 + 2], 1);
    CU_ASSERT_EQUAL(big[3 * 6 + 3], 1);
    // Pixel x=1, y=0 is 0: above (outside the image: itself, 0), left 1, right 0, below 1 -> E2 (D==H==1) becomes 1
    CU_ASSERT_EQUAL(big[1 * 6 + 2], 1);
    CU_ASSERT_EQUAL(big[0 * 6 + 2], 0);
}

void frame_key_test_suite(CU_pSuite suite) {
    ADD_TEST("Test fingerprint values are stable", test_fingerprint_is_stable);
    ADD_TEST("Test fingerprint depends on shape and pixels", test_fingerprint_depends_on_shape_and_pixels);
    ADD_TEST("Test path keys", test_path_keys);
    ADD_TEST("Test sprite fingerprint and copies", test_sprite_fingerprint);
    ADD_TEST("Test scale2x", test_scale2x);
}
