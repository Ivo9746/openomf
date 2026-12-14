#include "game/presentation/presentation_trace.h"
#include "game/presentation/presentation_events.h"
#include "game/utils/state_trace.h"
#include "utils/log.h"
#include <inttypes.h>
#include <stdio.h>

static FILE *trace_file = NULL;
static uint32_t event_cursor = 0;
static size_t allocations = 0;
static snap_hud last_hud;
static int last_shake_x = 0;
static int last_shake_y = 0;

bool presentation_trace_open(const path *filename) {
    if(!path_is_set(filename)) {
        return true;
    }
    trace_file = path_fopen(filename, "wb");
    if(trace_file == NULL) {
        log_error("Unable to open presentation trace file %s", path_c(filename));
        return false;
    }
    event_cursor = presentation_events_cursor();
    allocations = 0;
    last_hud.valid = false;
    last_shake_x = 0;
    last_shake_y = 0;
    return true;
}

void presentation_trace_close(void) {
    if(trace_file != NULL) {
        fprintf(trace_file, "# allocations %u\n", (unsigned)allocations);
        fclose(trace_file);
        trace_file = NULL;
    }
}

void presentation_trace_add_allocations(size_t count) {
    allocations += count;
}

static bool hud_changed(const snap_hud *hud) {
    if(!last_hud.valid) {
        return true;
    }
    for(int i = 0; i < 2; i++) {
        if(hud->players[i].health != last_hud.players[i].health ||
           hud->players[i].score != last_hud.players[i].score) {
            return true;
        }
    }
    return false;
}

void presentation_trace_tick(game_state *gs, const render_snapshot *snapshot) {
    if(trace_file == NULL) {
        return;
    }
    const bool covered = state_trace_covers_tick(gs);
    presentation_event event;
    while(presentation_events_read(&event_cursor, &event)) {
        // The log shows each event once: as it happened, not again when a rollback runs its tick again
        if(covered && !event.replayed && event.type != PRESENTATION_EVENT_REWIND) {
            fprintf(trace_file, "%" PRIu32 " %s p%u %d %d\n", event.tick, presentation_event_name(event.type),
                    event.player_id + 1u, event.pos.x, event.pos.y);
        }
    }
    if(covered && snapshot->hud.valid && hud_changed(&snapshot->hud)) {
        const snap_hud_player *p = snapshot->hud.players;
        fprintf(trace_file, "%" PRIu32 " hud %d %d %d %d\n", snapshot->tick, p[0].health, p[1].health, p[0].score,
                p[1].score);
        last_hud = snapshot->hud;
    }
    if(covered && (snapshot->shake_x != last_shake_x || snapshot->shake_y != last_shake_y)) {
        fprintf(trace_file, "%" PRIu32 " shake %d %d\n", snapshot->tick, snapshot->shake_x, snapshot->shake_y);
        last_shake_x = snapshot->shake_x;
        last_shake_y = snapshot->shake_y;
    }
}
