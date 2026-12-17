/**
 * @file render_snapshot.h
 * @brief Read-only copy of everything a renderer needs to draw the game objects of one tick.
 * @details This is the seam between simulation and presentation (docs/hd-remaster/08-hd-renderer-architecture.md).
 *          The simulation fills a snapshot with game_state_build_snapshot(); renderers only read it.
 *          Nothing here feeds back into the simulation, and nothing allocates memory.
 * @copyright MIT License
 */

#ifndef RENDER_SNAPSHOT_H
#define RENDER_SNAPSHOT_H

#include "utils/vec.h"
#include "video/surface.h"
#include <stdbool.h>
#include <stdint.h>

// Same as the number of quads the classic OpenGL3 renderer can draw in one frame.
#define SNAP_MAX_OBJECTS 2048

typedef struct object_t object;
typedef struct game_state_t game_state;

typedef enum snap_layer
{
    SNAP_LAYER_NONE = 0, ///< Not on a drawn layer, but may still cast a shadow
    SNAP_LAYER_BOTTOM,
    SNAP_LAYER_HAR_PASSIVE, ///< Player HAR, drawn behind the middle layer
    SNAP_LAYER_MIDDLE,
    SNAP_LAYER_HAR_ACTIVE, ///< Player HAR, drawn in front of the middle layer
    SNAP_LAYER_TOP,
} snap_layer;

typedef struct snap_object {
    uint32_t object_id; ///< Stable across ticks; pairs objects between two snapshots
    snap_layer layer;
    int player_id; ///< 0 or 1 for the player HARs, otherwise -1

    // The displayed frame
    const surface *surface; ///< Original sprite. NULL in render_snapshot_buffer_previous(), see there
    int anim_id;
    int sprite_id;
    vec2i sprite_pos; ///< Sprite origin relative to the object

    // Placement, in 320x200 units
    vec2pt pos;
    vec2i correction;      ///< Frame-specific offset (o tags)
    int shadow_correction; ///< Extra vertical offset for the shadow
    int8_t direction;      ///< OBJECT_FACE_*
    uint8_t flip_mode;     ///< FLIP_*, without the flip caused by direction
    float x_percent;
    float y_percent;

    // Look
    uint32_t effects; ///< EFFECT_* bits of the frame and the animation together
    uint8_t opacity;
    uint8_t pal_offset;
    uint8_t pal_limit;
    bool casts_shadow;
    uint8_t anchor; ///< video_anchor: playfield, or HUD at an edge of a widescreen view
    bool debris;    ///< Classic sparks, oil and scrap (LAYER_SCRAP), which HD particles can replace
    bool hazard;    ///< An arena hazard (LAYER_HAZARD): fireball, electric arc, bomb... which glows in HD
} snap_object;

#define SNAP_HUD_TEXT_LEN 48
#define SNAP_HUD_MAX_TEXTS 8 // CHR_SCORE_MAX_VISIBLE_TEXTS

/** @brief A score text flying from where it was scored to the score (see chr_score_visible_texts). */
typedef struct snap_hud_text {
    char text[SNAP_HUD_TEXT_LEN];
    int16_t x, y;        ///< 320x200 units
    float anchor_amount; ///< 0 = playfield, 1 = at its edge of a widescreen view
} snap_hud_text;

typedef struct snap_hud_player {
    int health;
    int health_max;
    int endurance; ///< Counts up with damage: 0 is fully rested
    int endurance_max;
    int score;

    // The texts of the HUD, as the classic HUD shows them
    bool show_name; ///< Pilot and HAR name (player 2 has none without a pilot)
    char name[SNAP_HUD_TEXT_LEN];
    char har[SNAP_HUD_TEXT_LEN];
    bool show_total; ///< The total score
    char total[SNAP_HUD_TEXT_LEN];
    int ping; ///< Network round trip / 2 in ms; -1 = not a network player
    int text_count;
    snap_hud_text texts[SNAP_HUD_MAX_TEXTS];
} snap_hud_player;

typedef struct snap_hud {
    bool valid;  ///< False outside of fights
    bool hidden; ///< The HUD is hidden (--hide-ui, the visual debugger)
    snap_hud_player players[2];
} snap_hud;

typedef struct render_snapshot {
    uint32_t tick;
    unsigned int scene_id;
    int ms_per_tick;
    int shake_x; ///< Screen offset for this tick, in 320x200 units
    int shake_y;
    int shake_h; ///< Screen shake counters: ticks left, and how strong (screen shake v2 draws from these)
    int shake_v;
    const surface *background;
    snap_hud hud;
    int count;
    snap_object objects[SNAP_MAX_OBJECTS]; ///< In simulation order
} render_snapshot;

/**
 * @brief The snapshots of the last two dynamic ticks.
 * @details Large: keep it in static storage, not on the stack.
 */
typedef struct render_snapshot_buffer {
    render_snapshot snapshots[2];
    int current;
} render_snapshot_buffer;

/**
 * @brief Copy the drawable state of one object.
 * @return false if the object has nothing to draw; dst is then left alone.
 */
bool snap_object_from_object(snap_object *dst, const object *src);

/** @brief Start a new tick: the current snapshot becomes the previous one, and a new one is built. */
void render_snapshot_buffer_advance(render_snapshot_buffer *buffer, game_state *gs);

/**
 * @brief Rebuild the current snapshot without starting a new tick.
 * @details Call before drawing. Static ticks, input events and scene changes also alter what is on screen, and a
 *          scene change frees the surfaces that an older snapshot points to.
 */
void render_snapshot_buffer_refresh(render_snapshot_buffer *buffer, game_state *gs);

/** @brief Snapshot of the latest dynamic tick. */
const render_snapshot *render_snapshot_buffer_current(const render_snapshot_buffer *buffer);

/**
 * @brief Snapshot of the dynamic tick before the current one, for interpolating positions by object_id.
 * @details Its surface pointers are all NULL, because the scene that owned them may be gone.
 */
const render_snapshot *render_snapshot_buffer_previous(const render_snapshot_buffer *buffer);

#endif // RENDER_SNAPSHOT_H
