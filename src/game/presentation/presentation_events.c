#include "game/presentation/presentation_events.h"

static presentation_event events[PRESENTATION_EVENT_CAPACITY];
static uint32_t events_written = 0; // may wrap around
static struct random_t effects_random = {1};

void presentation_events_push(const presentation_event *event) {
    events[events_written % PRESENTATION_EVENT_CAPACITY] = *event;
    events_written++;
}

void presentation_events_rewind(uint32_t tick) {
    presentation_event event = {0};
    event.type = PRESENTATION_EVENT_REWIND;
    event.tick = tick;
    presentation_events_push(&event);
}

uint32_t presentation_events_cursor(void) {
    return events_written;
}

bool presentation_events_read(uint32_t *cursor, presentation_event *event) {
    uint32_t unread = events_written - *cursor;
    if(unread == 0) {
        return false;
    }
    if(unread > PRESENTATION_EVENT_CAPACITY) {
        *cursor = events_written - PRESENTATION_EVENT_CAPACITY;
    }
    *event = events[*cursor % PRESENTATION_EVENT_CAPACITY];
    (*cursor)++;
    return true;
}

const char *presentation_event_name(presentation_event_type type) {
    static const char *const names[PRESENTATION_EVENT_TYPE_COUNT] = {
        "hit",  "hit-projectile", "hit-hazard", "block",       "block-projectile", "wall", "land",
        "stun", "defeat",         "scrap",      "destruction",      "rewind",
    };
    return type < PRESENTATION_EVENT_TYPE_COUNT ? names[type] : "unknown";
}

struct random_t *presentation_random(void) {
    return &effects_random;
}
