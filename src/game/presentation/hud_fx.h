/**
 * @file hud_fx.h
 * @brief The HD fight HUD for the OpenGL3-HD renderer (docs/hd-remaster/21-phase10-results.md).
 * @details Presentation only: built from the render snapshot, never read by the simulation. In two steps:
 *          hud_model_build() turns the snapshot into what the HUD shows (bar fills, the damage trail, flashing,
 *          texts), and hud_fx_build() turns that into rectangles and letters for the renderer (video_hud.h).
 *          The bar fills are always the values of the last tick, also between ticks. Only the damage trail moves
 *          in display time: it holds for a moment after a hit and then drains to the fill. It is worked out from
 *          the health of past ticks, so it looks the same at any frame rate, and a rollback cannot leave damage on
 *          it that was taken back.
 * @copyright MIT License
 */

#ifndef HUD_FX_H
#define HUD_FX_H

#include "game/presentation/render_snapshot.h"
#include "video/video_hud.h"
#include <stdbool.h>
#include <stdint.h>

#define HUD_TRAIL_HISTORY 96  ///< Ticks of health kept for the damage trail
#define HUD_TRAIL_HOLD 18.0f  ///< Ticks the trail stays before it drains
#define HUD_TRAIL_DRAIN 0.02f ///< Part of a full bar the trail drains per tick
#define HUD_FLASH_TICKS 10    ///< A flashing bar changes every this many ticks (as the classic HUD)
#define HUD_FONT_CELL 6       ///< The HUD font (FONT_SMALL): 6x6 units per letter
#define HUD_TEXT_BOX_W 155    ///< Width of the classic HUD's text boxes, for right aligned texts

/** @brief Health of past ticks, for the damage trail. */
typedef struct hud_trail {
    struct {
        uint32_t tick;
        float health; ///< 0..1
    } past[2][HUD_TRAIL_HISTORY];
    int count[2]; ///< Oldest first
    unsigned int scene_id;
    bool valid;
} hud_trail;

typedef struct hud_bar_model {
    float fill;    ///< 0..1: the value of the last tick
    float trail;   ///< fill..1: damage just taken, still shown behind the fill
    bool flash;    ///< Flashing (endurance under half)
    bool flash_on; ///< In the flashing bar's other colour at this tick
} hud_bar_model;

/** @brief What the HD HUD shows in a frame. */
typedef struct hud_model {
    bool visible;
    hud_bar_model health[2];
    hud_bar_model endurance[2];
    const snap_hud *hud; ///< Texts, from the snapshot
} hud_model;

void hud_trail_reset(hud_trail *trail);
/** @brief Add the health of a tick (once per dynamic tick; a tick seen again after a rollback replaces it). */
void hud_trail_observe(hud_trail *trail, const render_snapshot *snapshot);

/** @brief Health bar fill: as the classic HUD (clamped health / max health). */
float hud_health_fill(const snap_hud_player *player);
/** @brief Endurance bar fill: as the classic HUD (rest left / max endurance; empty while endurance is below 0). */
float hud_endurance_fill(const snap_hud_player *player);

/**
 * @brief What the HUD shows for a snapshot.
 * @param snapshot Snapshot drawn: its HUD values are those of the last tick
 * @param trail Past health for the damage trail; NULL: no trail
 * @param time Display time in ticks (between the tick before and the last tick)
 */
void hud_model_build(const render_snapshot *snapshot, const hud_trail *trail, float time, hud_model *out);

/**
 * @brief Rectangles and letters of the HUD: the classic HUD's layout, in 320x200 units.
 * @param font The HUD font, or NULL for no letters
 * @return Number of items
 */
int hud_fx_build(const hud_model *model, const video_hud_font *font, video_hud *out);

/** @brief Width in units of a HUD text. */
int hud_text_width(const char *text);

/** @brief The HUD font, made from the game's small font on first use; NULL if the fonts are not loaded. */
const video_hud_font *hud_fx_font(void);
void hud_fx_close(void);

/**
 * @brief Whether the HD HUD is drawn in place of the classic one: OpenGL3-HD, HUD set to HD, and the console is
 *        closed (the console is drawn into the game's picture, under the HD HUD).
 */
bool hud_fx_replaces_classic(void);

#endif // HUD_FX_H
