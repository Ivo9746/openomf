#include "game/utils/state_trace.h"
#include "formats/rec.h"
#include "game/game_player.h"
#include "game/game_state.h"
#include "game/objects/har.h"
#include "game/protos/object.h"
#include "game/protos/scene.h"
#include "game/scenes/arena.h"
#include "utils/log.h"
#include "utils/random.h"
#include "utils/vector.h"

#include <inttypes.h>
#include <stdio.h>

static FILE *trace_file = NULL;
static unsigned int last_rec_id = UINT32_MAX;
static uint32_t int_tick_base = 0; // gs->int_tick at the arena's first tick

bool state_trace_open(const path *filename) {
    if(!path_is_set(filename)) {
        return true;
    }
    trace_file = path_fopen(filename, "wb");
    if(trace_file == NULL) {
        log_error("Unable to open state trace file %s", path_c(filename));
        return false;
    }
    last_rec_id = UINT32_MAX;
    log_info("Writing simulation state trace to %s", path_c(filename));
    return true;
}

void state_trace_close(void) {
    if(trace_file != NULL) {
        fclose(trace_file);
        trace_file = NULL;
    }
}

// 32-bit FNV-1a over little chunks of integer state.
static uint32_t fnv_u32(uint32_t hash, uint32_t value) {
    for(int i = 0; i < 4; i++) {
        hash ^= (value >> (i * 8)) & 0xFF;
        hash *= 16777619u;
    }
    return hash;
}

static bool match_all(const object *obj, void *userdata) {
    (void)obj;
    (void)userdata;
    return true;
}

uint32_t state_trace_full_hash(game_state *gs) {
    uint32_t h = 2166136261u;
    h = fnv_u32(h, gs->tick);
    h = fnv_u32(h, (uint32_t)gs->sc->id);
    h = fnv_u32(h, random_get_seed(&gs->rand));
    h = fnv_u32(h, rand_get_seed());
    h = fnv_u32(h, (uint32_t)gs->hit_pause);
    h = fnv_u32(h, (uint32_t)gs->screen_shake_horizontal);
    h = fnv_u32(h, (uint32_t)gs->screen_shake_vertical);

    vector objs;
    vector_create(&objs, sizeof(object *));
    game_state_find_objects(gs, &objs, match_all, NULL);
    h = fnv_u32(h, vector_size(&objs));
    for(unsigned i = 0; i < vector_size(&objs); i++) {
        object *obj = *(object **)vector_get(&objs, i);
        h = fnv_u32(h, obj->id);
        h = fnv_u32(h, (uint32_t)obj->group);
        h = fnv_u32(h, obj->layers);
        h = fnv_u32(h, (uint32_t)obj->pos.x);
        h = fnv_u32(h, (uint32_t)obj->pos.y);
        h = fnv_u32(h, (uint32_t)obj->vel.x);
        h = fnv_u32(h, (uint32_t)obj->vel.y);
        h = fnv_u32(h, (uint32_t)obj->direction);
        h = fnv_u32(h, obj->cur_animation != NULL ? (uint32_t)obj->cur_animation->id : UINT32_MAX);
        h = fnv_u32(h, (uint32_t)obj->cur_sprite_id);
        h = fnv_u32(h, obj->halt);
        if(obj->group == GROUP_HAR && obj->userdata != NULL) {
            const har *hr = obj->userdata;
            h = fnv_u32(h, (uint32_t)hr->health);
            h = fnv_u32(h, (uint32_t)hr->endurance);
            h = fnv_u32(h, hr->state);
            h = fnv_u32(h, hr->executing_move);
        }
    }
    vector_free(&objs);
    return h;
}

static bool hars_present(game_state *gs) {
    for(int i = 0; i < 2; i++) {
        game_player *gp = game_state_get_player(gs, i);
        if(game_state_find_object(gs, game_player_get_har_obj_id(gp)) == NULL) {
            return false;
        }
    }
    return true;
}

// Last tick that carries recorded input or assertions (same rule as rec_controller's max_tick).
static uint32_t rec_last_input_tick(const sd_rec_file *rec) {
    uint32_t max_tick = 0;
    iterator it;
    sd_rec_move *move;
    vector_iter_begin(&rec->moves, &it);
    foreach(it, move) {
        if((move->lookup_id == 2 || move->lookup_id == 10) && move->tick > max_tick) {
            max_tick = move->tick;
        }
    }
    return max_tick;
}

bool state_trace_covers_tick(game_state *gs) {
    static const sd_rec_file *cached_rec = NULL;
    static unsigned int cached_rec_id = UINT32_MAX;
    static uint32_t rec_end_tick = 0;

    if(gs->offscreen || !scene_is_arena(gs->sc)) {
        return false;
    }
    // Once the arena has asked for a scene change, the switch itself happens on the wall-clock driven
    // static tick, so how many dynamic ticks still run before it varies from run to run. Stop here.
    if(gs->next_id != gs->this_id) {
        return false;
    }
    if(is_rec_playback(gs)) {
        if(gs->rec != cached_rec || gs->rec_playback_id != cached_rec_id) {
            cached_rec = gs->rec;
            cached_rec_id = gs->rec_playback_id;
            rec_end_tick = rec_last_input_tick(gs->rec) + 1;
        }
        // After the recording's input runs out, the scene exit is scheduled on the wall-clock driven
        // static tick, so the number of trailing ticks varies from run to run. They are not part of the test.
        return gs->tick <= rec_end_tick;
    }
    return true;
}

void state_trace_tick(game_state *gs) {
    if(trace_file == NULL || !state_trace_covers_tick(gs)) {
        return;
    }
    if(is_rec_playback(gs)) {
        if(gs->rec_playback_id != last_rec_id) {
            last_rec_id = gs->rec_playback_id;
            fprintf(trace_file, "# rec %u %s\n", gs->rec_playback_id,
                    path_c(&gs->init_flags->rec_files[gs->rec_playback_id]));
        }
    } else if(gs->tick == 1) {
        // Arena ticks restart at every scene change: label each match (demo soak)
        const sd_pilot *p0 = game_state_get_player(gs, 0)->pilot;
        const sd_pilot *p1 = game_state_get_player(gs, 1)->pilot;
        fprintf(trace_file, "# arena %u har %u %u pilot %u %u\n", (unsigned)gs->sc->id, (unsigned)p0->har_id,
                (unsigned)p1->har_id, (unsigned)p0->pilot_id, (unsigned)p1->pilot_id);
    }
    if(gs->tick == 1) {
        int_tick_base = gs->int_tick;
    }
    uint32_t arena_hash = hars_present(gs) ? arena_state_hash(gs) : 0;
    fprintf(trace_file, "%" PRIu32 " %" PRIu32 " %08" PRIx32 " %08" PRIx32 "\n", gs->tick, gs->int_tick - int_tick_base,
            arena_hash, state_trace_full_hash(gs));
}
