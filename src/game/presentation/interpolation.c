#include "game/presentation/interpolation.h"
#include "utils/fixedpt.h"
#include "video/enums.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

// Object id -> index in the previous snapshot. Open addressing, at most half full. An entry is valid when its
// generation is the current one, so the table never needs clearing.
#define INDEX_SIZE 4096
#define INDEX_MASK (INDEX_SIZE - 1)

typedef struct index_entry {
    uint32_t generation;
    uint32_t object_id;
    int index;
} index_entry;

static index_entry index_table[INDEX_SIZE];
static uint32_t index_generation = 0;

static uint32_t hash_id(uint32_t id) {
    id ^= id >> 16;
    id *= 0x7feb352dU;
    id ^= id >> 15;
    return id & INDEX_MASK;
}

static void index_build(const render_snapshot *snapshot) {
    index_generation++;
    if(index_generation == 0) { // wrapped: old entries could look valid again
        memset(index_table, 0, sizeof(index_table));
        index_generation = 1;
    }
    for(int i = 0; i < snapshot->count; i++) {
        uint32_t slot = hash_id(snapshot->objects[i].object_id);
        while(index_table[slot].generation == index_generation) {
            slot = (slot + 1) & INDEX_MASK;
        }
        index_table[slot].generation = index_generation;
        index_table[slot].object_id = snapshot->objects[i].object_id;
        index_table[slot].index = i;
    }
}

static int index_find(uint32_t object_id) {
    uint32_t slot = hash_id(object_id);
    while(index_table[slot].generation == index_generation) {
        if(index_table[slot].object_id == object_id) {
            return index_table[slot].index;
        }
        slot = (slot + 1) & INDEX_MASK;
    }
    return -1;
}

bool render_snapshot_can_interpolate(const render_snapshot *previous, const render_snapshot *current) {
    return previous->count > 0 && previous->scene_id == current->scene_id && current->tick >= previous->tick &&
           current->tick - previous->tick <= 1;
}

static fixedpt lerp_fixed(fixedpt from, fixedpt to, float alpha) {
    return from + (fixedpt)lroundf((float)(to - from) * alpha);
}

static bool jumped(vec2pt from, vec2pt to) {
    const fixedpt limit = fixedpt_fromint(INTERP_TELEPORT_UNITS);
    const fixedpt dx = to.x - from.x;
    const fixedpt dy = to.y - from.y;
    return dx > limit || dx < -limit || dy > limit || dy < -limit;
}

void render_snapshot_interpolate(const render_snapshot *previous, const render_snapshot *current, float alpha,
                                 render_snapshot *out, interp_stats *stats) {
    memcpy(out, current, offsetof(render_snapshot, objects) + (size_t)current->count * sizeof(snap_object));
    if(alpha >= 1.0f) {
        return;
    }
    if(!render_snapshot_can_interpolate(previous, current)) {
        if(stats != NULL) {
            stats->reset_frames++;
        }
        return;
    }
    if(alpha < 0.0f) {
        alpha = 0.0f;
    }

    interp_stats counts = {0};
    counts.frames = 1;
    index_build(previous);
    for(int i = 0; i < out->count; i++) {
        snap_object *obj = &out->objects[i];
        if(obj->anchor != VIDEO_ANCHOR_PLAYFIELD) {
            continue; // HUD: stays where the game puts it
        }
        const int p = index_find(obj->object_id);
        if(p < 0) {
            counts.new_objects++;
            continue;
        }
        const vec2pt from = previous->objects[p].pos;
        if(jumped(from, obj->pos)) {
            counts.teleports++;
            continue;
        }
        obj->pos.x = lerp_fixed(from.x, obj->pos.x, alpha);
        obj->pos.y = lerp_fixed(from.y, obj->pos.y, alpha);
        counts.moved++;
    }

    if(stats != NULL) {
        stats->frames += counts.frames;
        stats->moved += counts.moved;
        stats->new_objects += counts.new_objects;
        stats->teleports += counts.teleports;
    }
}
