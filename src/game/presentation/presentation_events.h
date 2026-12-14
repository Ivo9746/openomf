/**
 * @file presentation_events.h
 * @brief Things that happened in the fight, for effects such as sparks, lights and camera work.
 * @details The simulation writes events and never reads them back. Every reader keeps its own cursor, so readers do
 *          not affect each other, and nothing has to be cleared. The queue has a fixed size: a reader that falls more
 *          than PRESENTATION_EVENT_CAPACITY events behind loses the oldest ones.
 *          When the simulation goes back in time (a netplay rollback, or stepping back through a REC) it writes a
 *          PRESENTATION_EVENT_REWIND first, then the events of the ticks it runs again. Ticks that are run again out of
 *          sight (netplay re-simulation) produce events with replayed set. Readers that show effects match those
 *          against what they already showed (effects.h); readers that log what happened skip them.
 * @copyright MIT License
 */

#ifndef PRESENTATION_EVENTS_H
#define PRESENTATION_EVENTS_H

#include "utils/random.h"
#include "utils/vec.h"
#include <stdbool.h>
#include <stdint.h>

#define PRESENTATION_EVENT_CAPACITY 256 // must be a power of two

typedef enum presentation_event_type
{
    PRESENTATION_EVENT_HIT = 0, ///< Hit by the other HAR
    PRESENTATION_EVENT_HIT_PROJECTILE,
    PRESENTATION_EVENT_HIT_HAZARD,
    PRESENTATION_EVENT_BLOCK,
    PRESENTATION_EVENT_BLOCK_PROJECTILE,
    PRESENTATION_EVENT_WALL,
    PRESENTATION_EVENT_LAND,
    PRESENTATION_EVENT_STUN,
    PRESENTATION_EVENT_DEFEAT,
    PRESENTATION_EVENT_SCRAP,
    PRESENTATION_EVENT_DESTRUCTION,
    PRESENTATION_EVENT_REWIND, ///< The simulation went back to the start of tick; no player, no position
    PRESENTATION_EVENT_TYPE_COUNT
} presentation_event_type;

typedef struct presentation_event {
    presentation_event_type type;
    uint8_t player_id; ///< The HAR it happened to
    uint32_t tick;     ///< Simulation tick
    vec2i pos;         ///< Point of impact if there is one, otherwise the HAR's position
    int8_t direction;  ///< Which way the HAR faces: OBJECT_FACE_LEFT (-1) or OBJECT_FACE_RIGHT (1)
    bool replayed;     ///< Written while the simulation runs ticks again out of sight (netplay rollback)
} presentation_event;

void presentation_events_push(const presentation_event *event);

/** @brief Tell readers that the simulation went back to the start of tick, and will run the ticks after it again. */
void presentation_events_rewind(uint32_t tick);

/** @brief Cursor for a new reader, which will only see events from now on. */
uint32_t presentation_events_cursor(void);

/**
 * @brief Read the next event.
 * @param cursor Reader's position, moved forward by this call
 * @return false if there are no more events
 */
bool presentation_events_read(uint32_t *cursor, presentation_event *event);

const char *presentation_event_name(presentation_event_type type);

/**
 * @brief Random numbers for visual effects.
 * @details Effects must use this one, and never rand_*() or the game state's generator: those belong to the
 *          simulation, and drawing from them would change fights, replays and netplay.
 */
struct random_t *presentation_random(void);

#endif // PRESENTATION_EVENTS_H
