#ifndef SPRITE_H
#define SPRITE_H

#include "resources/frame_key.h"
#include "utils/vec.h"
#include "video/surface.h"

typedef struct sprite_t {
    int id;
    vec2i pos;
    surface *data; // what is drawn: the original image, or a replacement from a mod / HD pack
    // The original image when `data` is a replacement, otherwise NULL. Collision and size always come from the
    // original (sprite_get_collision_surface), so replacement art cannot change gameplay.
    surface *collision;
    bool owned; // if we own the `data` and `collision` surfaces
    frame_key key; // which original frame this is (for HD replacements); not set for sprites made at runtime
} sprite;

void sprite_create(sprite *sp, void *src, int id);
void sprite_create_custom(sprite *sp, vec2i pos, surface *sur);
void sprite_create_reference(sprite *sp, void *src, int id, const sprite *target);
void sprite_set_replacement(sprite *sp, void *replacement);
int sprite_clone(sprite *src, sprite *dst);
void sprite_free(sprite *sp);

vec2i sprite_get_size(const sprite *s);
const surface *sprite_get_collision_surface(const sprite *s);
uint64_t sprite_original_fingerprint(const sprite *s);
sprite *sprite_copy(sprite *src);

#endif // SPRITE_H
