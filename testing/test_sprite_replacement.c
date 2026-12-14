#include "common.h"
#include "formats/sprite.h"
#include "formats/vga_image.h"
#include "resources/sprite.h"
#include "utils/allocator.h"

#include <string.h>

// An sd_sprite of w x h pixels, all of palette index `color`.
static void make_sd_sprite(sd_sprite *dst, int w, int h, uint8_t color) {
    sd_vga_image img;
    sd_vga_image_create(&img, w, h);
    memset(img.data, color, (size_t)w * h);
    sd_sprite_create(dst);
    sd_sprite_vga_encode(dst, &img);
    dst->pos = vec2i_create(-3, -7);
    sd_vga_image_free(&img);
}

static void test_without_replacement(void) {
    sd_sprite original;
    make_sd_sprite(&original, 4, 3, 10);
    sprite sp;
    sprite_create(&sp, &original, 0);

    CU_ASSERT_PTR_NULL(sp.collision);
    CU_ASSERT_PTR_EQUAL(sprite_get_collision_surface(&sp), sp.data);
    CU_ASSERT_EQUAL(sprite_get_size(&sp).x, 4);
    CU_ASSERT_EQUAL(sprite_get_size(&sp).y, 3);

    sprite_free(&sp);
    sd_sprite_free(&original);
}

static void test_replacement_is_drawn_original_collides(void) {
    sd_sprite original, hd;
    make_sd_sprite(&original, 4, 3, 10);
    make_sd_sprite(&hd, 16, 12, 50);
    sprite sp;
    sprite_create(&sp, &original, 0);
    sprite_set_replacement(&sp, &hd);

    // Drawn: the replacement, in the original's rectangle
    CU_ASSERT_EQUAL(sp.data->w, 16);
    CU_ASSERT_EQUAL(sp.data->h, 12);
    CU_ASSERT_EQUAL(sp.data->render_w, 4);
    CU_ASSERT_EQUAL(sp.data->render_h, 3);
    CU_ASSERT_EQUAL(sp.data->data[0], 50);
    CU_ASSERT_EQUAL(sp.pos.x, -3);
    CU_ASSERT_EQUAL(sp.pos.y, -7);

    // Collision and size: the original
    const surface *collision = sprite_get_collision_surface(&sp);
    CU_ASSERT_PTR_NOT_NULL_FATAL(collision);
    CU_ASSERT_EQUAL(collision->w, 4);
    CU_ASSERT_EQUAL(collision->h, 3);
    CU_ASSERT_EQUAL(collision->data[0], 10);
    CU_ASSERT_EQUAL(sprite_get_size(&sp).x, 4);
    CU_ASSERT_EQUAL(sprite_get_size(&sp).y, 3);

    // A second replacement still collides with the original
    sd_sprite hd2;
    make_sd_sprite(&hd2, 8, 6, 60);
    sprite_set_replacement(&sp, &hd2);
    CU_ASSERT_EQUAL(sp.data->data[0], 60);
    CU_ASSERT_PTR_EQUAL(sprite_get_collision_surface(&sp), collision);
    CU_ASSERT_EQUAL(sprite_get_size(&sp).x, 4);

    sprite_free(&sp);
    sd_sprite_free(&original);
    sd_sprite_free(&hd);
    sd_sprite_free(&hd2);
}

static void test_copy_and_reference_keep_original(void) {
    sd_sprite original, hd;
    make_sd_sprite(&original, 4, 3, 10);
    make_sd_sprite(&hd, 16, 12, 50);
    sprite sp;
    sprite_create(&sp, &original, 0);
    sprite_set_replacement(&sp, &hd);

    sprite *copy = sprite_copy(&sp);
    CU_ASSERT_PTR_NOT_NULL_FATAL(copy);
    CU_ASSERT_PTR_NOT_NULL(copy->collision);
    CU_ASSERT_PTR_NOT_EQUAL(copy->collision, sp.collision);
    CU_ASSERT_EQUAL(sprite_get_size(copy).x, 4);
    CU_ASSERT_EQUAL(copy->data->w, 16);
    sprite_free(copy);
    omf_free(copy);

    sprite ref;
    sprite_create_reference(&ref, &original, 1, &sp);
    CU_ASSERT_PTR_EQUAL(ref.data, sp.data);
    CU_ASSERT_PTR_EQUAL(ref.collision, sp.collision);
    CU_ASSERT_FALSE(ref.owned);
    sprite_free(&ref); // does not free the shared surfaces

    CU_ASSERT_EQUAL(sprite_get_collision_surface(&sp)->data[0], 10);
    sprite_free(&sp);
    sd_sprite_free(&original);
    sd_sprite_free(&hd);
}

void sprite_replacement_test_suite(CU_pSuite suite) {
    ADD_TEST("Test sprite without replacement", test_without_replacement);
    ADD_TEST("Test sprite replacement is drawn, original collides", test_replacement_is_drawn_original_collides);
    ADD_TEST("Test sprite copy and reference keep the original", test_copy_and_reference_keep_original);
}
