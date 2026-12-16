#include "game/presentation/classic_render.h"
#include "game/objects/arena_constraints.h"
#include "game/protos/object.h"
#include "resources/af_move.h"
#include "utils/miscmath.h"
#include "video/enums.h"
#include "video/hd_pack.h"
#include "video/video.h"

// Facing | Flip Flag | Result
//   0    |     0     |   0
//   1    |     0     |   1
//   0    |     1     |   1
//   1    |     1     |   0
static int effective_flip_mode(const snap_object *obj) {
    int flip_mode = obj->flip_mode;
    if(obj->direction == OBJECT_FACE_LEFT) {
        flip_mode ^= FLIP_HORIZONTAL;
    }
    return flip_mode;
}

void classic_render_object(const snap_object *obj) {
    // Position
    int x;
    int y;
    int w = obj->surface->render_w * obj->x_percent;
    int h = obj->surface->render_h * obj->y_percent;
    vec2i pos = vec2pt_to_i(obj->pos);

    // Set Y coord, take into account sprite flipping
    if(obj->flip_mode & FLIP_VERTICAL) {
        y = pos.y - ((obj->sprite_pos.y - obj->correction.y) * obj->y_percent) - h;

        if(obj->anim_id == ANIM_JUMPING) {
            y -= JUMP_COORD_ADJUSTMENT * 2;
        }
    } else {
        y = pos.y + ((obj->sprite_pos.y + obj->correction.y) * obj->y_percent);
    }

    // Set X coord, take into account the HAR facing.
    int flip_mode = effective_flip_mode(obj);
    if(flip_mode & FLIP_HORIZONTAL) {
        x = pos.x - ((obj->sprite_pos.x + obj->correction.x) * obj->x_percent) - w;
    } else {
        x = pos.x + ((obj->sprite_pos.x + obj->correction.x) * obj->x_percent);
    }

    uint8_t opacity = obj->opacity;
    int remap_offset = 0;
    int remap_rounds = 0;
    unsigned int options = 0;
    if(obj->effects & EFFECT_GLOW) {
        remap_rounds = 1;
        remap_offset = 3;

        if(obj->effects & EFFECT_SATURATE) {
            remap_rounds = 10;
        }
    } else if(obj->effects & EFFECT_SHADOW) {
        remap_rounds = 1;
        remap_offset = clamp((opacity * 4) >> 8, 0, 3) - 1;
        opacity = 255; // Reset opacity for rendering
    } else if(obj->effects & EFFECT_TRANSLUCENT) {
        options |= SPRITE_TRANSLUCENT;
    } else if(obj->effects & EFFECT_ADD) {
        options |= SPRITE_INDEX_ADD;
    }

    video_set_anchor((video_anchor)obj->anchor);
    video_draw_full(obj->surface, x, y, w, h, remap_offset, remap_rounds, obj->pal_offset, obj->pal_limit, opacity,
                    flip_mode, options);
}

// OpenGL3-HD soft shadows: a soft round shadow on the floor under the sprite, smaller and lighter the higher the
// object is above the floor. Drawn where the classic shadow would be: after the bottom layer, before the HARs.
#define SOFT_SHADOW_WIDTH 0.36f    // half width, as a part of the sprite's width
#define SOFT_SHADOW_STRENGTH 0.55f // darkness right under an object on the floor
#define SOFT_SHADOW_HEIGHT 120.0f  // units above the floor where the shadow is smallest and lightest

static void soft_shadow(const snap_object *obj) {
    const float w = (float)obj->surface->render_w * obj->x_percent;
    float left = fixedpt_tofloat(obj->pos.x);
    if(effective_flip_mode(obj) & FLIP_HORIZONTAL) {
        left += -((float)(obj->sprite_pos.x + obj->correction.x) * obj->x_percent) - w;
    } else {
        left += (float)(obj->sprite_pos.x + obj->correction.x) * obj->x_percent;
    }
    const float above = (float)ARENA_FLOOR - fixedpt_tofloat(obj->pos.y);
    const float k = clampf(above / SOFT_SHADOW_HEIGHT, 0.0f, 1.0f);
    const float half_w = w * SOFT_SHADOW_WIDTH * (1.0f - 0.35f * k);
    const float strength = SOFT_SHADOW_STRENGTH * (1.0f - 0.6f * k) * (float)obj->opacity / 255.0f;
    video_set_anchor((video_anchor)obj->anchor);
    video_draw_soft_shadow(left + w * 0.5f, (float)ARENA_FLOOR, half_w, strength);
}

void classic_render_shadow(const snap_object *obj) {
    if(!obj->casts_shadow) {
        return;
    }
    if(hd_pack_configured_shadows() == HD_SHADOWS_SOFT && video_hd_presentation() && video_has_lighting()) {
        soft_shadow(obj);
        return;
    }

    int x = vec2pt_to_i(obj->pos).x;
    int y = ARENA_FLOOR;
    int w = obj->surface->render_w * obj->x_percent;
    int h = (obj->surface->render_h * obj->y_percent) / 4;

    // Determine X
    int flip_mode = effective_flip_mode(obj);
    if(flip_mode & FLIP_HORIZONTAL) {
        x += -((obj->sprite_pos.x + obj->correction.x) * obj->x_percent) - w;
    } else {
        x += ((obj->sprite_pos.x + obj->correction.x) * obj->x_percent);
    }

    int correction_y = obj->correction.y + obj->shadow_correction;
    y += ((obj->sprite_pos.y + correction_y) * obj->y_percent) / 4;

    // Draw the shadow, using the texture data to determine which remap to use (uses the first four remaps)
    video_set_anchor((video_anchor)obj->anchor);
    video_draw_full(obj->surface, x, y, w, h, -1, 1, 0, 0, obj->opacity, flip_mode, SPRITE_SHADOW);
}

static void render_layer(const render_snapshot *snapshot, snap_layer layer) {
    for(int i = 0; i < snapshot->count; i++) {
        if(snapshot->objects[i].layer == layer) {
            classic_render_object(&snapshot->objects[i]);
        }
    }
}

// HARs on the same layer are drawn in player order, not in simulation order.
static void render_hars(const render_snapshot *snapshot, snap_layer layer) {
    for(int player_id = 0; player_id < 2; player_id++) {
        for(int i = 0; i < snapshot->count; i++) {
            const snap_object *obj = &snapshot->objects[i];
            if(obj->layer == layer && obj->player_id == player_id) {
                classic_render_object(obj);
            }
        }
    }
}

void classic_render_objects(const render_snapshot *snapshot) {
    render_layer(snapshot, SNAP_LAYER_BOTTOM);

    // cast object shadows (scrap, projectiles, etc)
    for(int i = 0; i < snapshot->count; i++) {
        classic_render_shadow(&snapshot->objects[i]);
    }

    render_hars(snapshot, SNAP_LAYER_HAR_PASSIVE);
    render_layer(snapshot, SNAP_LAYER_MIDDLE);
    render_hars(snapshot, SNAP_LAYER_HAR_ACTIVE);
    render_layer(snapshot, SNAP_LAYER_TOP);
}
