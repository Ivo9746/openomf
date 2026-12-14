#include "formats/sprite.h"
#include "resources/sprite.h"
#include "utils/allocator.h"
#include <stdlib.h>
#include <string.h>

void sprite_create_custom(sprite *sp, vec2i pos, surface *data) {
    sp->id = -1;
    sp->pos = pos;
    sp->data = data;
    sp->collision = NULL;
    memset(&sp->key, 0, sizeof(sp->key));
}

void sprite_create(sprite *sp, void *src, int id) {
    sd_sprite *sdsprite = (sd_sprite *)src;
    sp->id = id;
    sp->pos = sdsprite->pos;

    sp->collision = NULL;
    memset(&sp->key, 0, sizeof(sp->key));

    if(sdsprite->width == 0 || sdsprite->height == 0) {
        sp->data = NULL;
        sp->owned = false;
        return;
    }

    // Load data
    sp->data = omf_calloc(1, sizeof(surface));
    sp->owned = true;
    sd_vga_image raw;
    sd_sprite_vga_decode(&raw, sdsprite);
    surface_create_from_data(sp->data, raw.w, raw.h, (unsigned char *)raw.data);
    sp->data->render_w = sdsprite->render_width;
    sp->data->render_h = sdsprite->render_height;
    sd_vga_image_free(&raw);
}

void sprite_create_reference(sprite *sp, void *src, int id, const sprite *target) {
    sd_sprite *sdsprite = (sd_sprite *)src;
    sp->id = id;
    sp->pos = sdsprite->pos;
    sp->data = target->data;
    sp->collision = target->collision;
    sp->key = target->key;
    sp->owned = false;
}

/*
 * Draw `replacement` (an sd_sprite from a mod or HD pack) instead of the original image, which stays the collision
 * surface. The replacement may have any resolution: it is drawn into the original's rectangle.
 */
void sprite_set_replacement(sprite *sp, void *replacement) {
    sd_sprite *sdsprite = (sd_sprite *)replacement;
    if(!sp->owned || sp->data == NULL || sdsprite->width == 0 || sdsprite->height == 0) {
        return;
    }
    surface *display = omf_calloc(1, sizeof(surface));
    sd_vga_image raw;
    sd_sprite_vga_decode(&raw, sdsprite);
    surface_create_from_data(display, raw.w, raw.h, (unsigned char *)raw.data);
    sd_vga_image_free(&raw);
    display->render_w = sp->data->render_w;
    display->render_h = sp->data->render_h;

    if(sp->collision != NULL) {
        surface_free(sp->data);
        omf_free(sp->data);
    } else {
        sp->collision = sp->data;
    }
    sp->data = display;
}

int sprite_clone(sprite *src, sprite *dst) {
    memcpy(dst, src, sizeof(sprite));
    dst->data = omf_calloc(1, sizeof(surface));
    surface_create_from(dst->data, src->data);
    if(src->collision != NULL) {
        dst->collision = omf_calloc(1, sizeof(surface));
        surface_create_from(dst->collision, src->collision);
    }
    dst->owned = true;
    return 0;
}

void sprite_free(sprite *sp) {
    if(sp->owned) {
        surface_free(sp->data);
        omf_free(sp->data);
        if(sp->collision != NULL) {
            surface_free(sp->collision);
            omf_free(sp->collision);
        }
    }
}

const surface *sprite_get_collision_surface(const sprite *sp) {
    return sp->collision != NULL ? sp->collision : sp->data;
}

// Fingerprint of the original image (see frame_key.h); 0 if there is none
uint64_t sprite_original_fingerprint(const sprite *sp) {
    const surface *sfc = sprite_get_collision_surface(sp);
    if(sfc == NULL) {
        return 0;
    }
    uint64_t fingerprint = frame_fingerprint_begin(sfc->w, sfc->h, sfc->transparent);
    for(int i = 0; i < sfc->w * sfc->h; i++) {
        fingerprint = frame_fingerprint_add(fingerprint, (uint8_t)sfc->data[i]);
    }
    return fingerprint;
}

// Size of the original image, also when a replacement is drawn
vec2i sprite_get_size(const sprite *sp) {
    const surface *sfc = sprite_get_collision_surface(sp);
    if(sfc != NULL) {
        return vec2i_create(sfc->w, sfc->h);
    }
    return vec2i_create(0, 0);
}

sprite *sprite_copy(sprite *src) {
    if(src == NULL) {
        return NULL;
    }

    sprite *new = omf_calloc(1, sizeof(sprite));
    new->pos = src->pos;
    new->id = src->id;
    new->key = src->key;

    // Copy surface
    new->data = omf_calloc(1, sizeof(surface));
    surface_create_from(new->data, src->data);
    if(src->collision != NULL) {
        new->collision = omf_calloc(1, sizeof(surface));
        surface_create_from(new->collision, src->collision);
    }
    new->owned = true;
    return new;
}
