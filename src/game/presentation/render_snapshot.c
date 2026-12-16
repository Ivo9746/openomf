#include "game/presentation/render_snapshot.h"
#include "game/game_state.h"
#include "game/objects/har.h"
#include "game/protos/object.h"
#include "utils/miscmath.h"

static uint8_t sprite_opacity(const player_sprite_state *state) {
    if(state->duration > 0) {
        float moment = (float)state->timer / (float)state->duration;
        float d = ((float)state->blend_finish - (float)state->blend_start) * moment;
        return clamp(state->blend_start + d, 0, 255);
    }
    return state->blend_finish;
}

bool snap_object_from_object(snap_object *dst, const object *src) {
    if(src->cur_sprite_id < 0) {
        return false;
    }
    const sprite *cur_sprite = animation_get_sprite(src->cur_animation, src->cur_sprite_id);
    if(cur_sprite == NULL) {
        return false;
    }

    dst->object_id = src->id;
    dst->layer = SNAP_LAYER_NONE;
    dst->player_id = -1;
    dst->surface = cur_sprite->data;
    dst->anim_id = src->cur_animation->id;
    dst->sprite_id = src->cur_sprite_id;
    dst->sprite_pos = cur_sprite->pos;
    dst->pos = src->pos;
    dst->correction = src->sprite_state.o_correction;
    dst->shadow_correction = src->o_shadow_correction;
    dst->direction = src->direction;
    dst->flip_mode = src->sprite_state.flipmode;
    dst->x_percent = src->x_percent;
    dst->y_percent = src->y_percent;
    dst->effects = src->animation_video_effects | src->frame_video_effects;
    dst->opacity = sprite_opacity(&src->sprite_state);
    dst->pal_offset = src->pal_offset;
    dst->pal_limit = src->pal_limit;
    dst->casts_shadow = src->cast_shadow;
    dst->anchor = src->hud_anchor;
    dst->debris = (src->layers & LAYER_SCRAP) != 0 && src->group != GROUP_HAR;
    dst->hazard = (src->layers & LAYER_HAZARD) != 0 && src->group != GROUP_HAR;
    return true;
}

void render_snapshot_buffer_advance(render_snapshot_buffer *buffer, game_state *gs) {
    render_snapshot *previous = &buffer->snapshots[buffer->current];
    for(int i = 0; i < previous->count; i++) {
        previous->objects[i].surface = NULL;
    }
    previous->background = NULL;

    buffer->current = !buffer->current;
    render_snapshot_buffer_refresh(buffer, gs);
}

void render_snapshot_buffer_refresh(render_snapshot_buffer *buffer, game_state *gs) {
    game_state_build_snapshot(gs, &buffer->snapshots[buffer->current]);
}

const render_snapshot *render_snapshot_buffer_current(const render_snapshot_buffer *buffer) {
    return &buffer->snapshots[buffer->current];
}

const render_snapshot *render_snapshot_buffer_previous(const render_snapshot_buffer *buffer) {
    return &buffer->snapshots[!buffer->current];
}
