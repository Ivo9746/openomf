/**
 * @file video_hud.h
 * @brief The fight HUD as renderers draw it in screen resolution (OpenGL3-HD), made by the presentation side
 *        (game/presentation/hud_fx.h).
 * @details Items are rectangles and letters in 320x200 units. The renderer moves left and right anchored items to
 *          their edge of a widescreen view, draws them over everything else (after lighting and bloom, and without
 *          screen shake), and picks their colours: from the HD pack's HUD theme, or from the game's palette.
 * @copyright MIT License
 */

#ifndef VIDEO_HUD_H
#define VIDEO_HUD_H

#include <stdbool.h>
#include <stdint.h>

#define VIDEO_HUD_MAX_ITEMS 2048
#define VIDEO_HUD_FIRST_GLYPH 32 // the fonts start at the space
#define VIDEO_HUD_GLYPHS 224

/** @brief What an item is: the renderer gives every role its colour (hd_pack.h, hud.tsv). */
typedef enum video_hud_color
{
    VIDEO_HUD_FRAME = 0,   ///< Bar frame
    VIDEO_HUD_BACK,        ///< Empty part of a bar
    VIDEO_HUD_BACK_FLASH,  ///< Empty part of a flashing bar, every other moment
    VIDEO_HUD_HEALTH,      ///< Health bar fill
    VIDEO_HUD_ENDURANCE,   ///< Endurance bar fill
    VIDEO_HUD_TRAIL,       ///< Damage that was just taken: drains away after a moment
    VIDEO_HUD_TEXT,        ///< Letters
    VIDEO_HUD_TEXT_SHADOW, ///< Shadow and outline of the letters
    VIDEO_HUD_COLOR_COUNT,
    VIDEO_HUD_CUSTOM = 255, ///< The item's own colour (rgba), not themed: the art viewer's marks
} video_hud_color;

typedef enum video_hud_kind
{
    VIDEO_HUD_RECT = 0, ///< A rectangle in its colour (top to bottom: top, middle, bottom colour of the role)
    VIDEO_HUD_GLYPH,    ///< A letter of the HUD font, outlined in VIDEO_HUD_TEXT_SHADOW's colour
} video_hud_kind;

typedef struct video_hud_item {
    float x, y, w, h;    ///< 320x200 units. A glyph's box is its font cell
    float anchor_amount; ///< How far a left or right anchored item moves to its edge (0..1)
    float alpha;         ///< Extra opacity, 0..1
    uint8_t kind;        ///< video_hud_kind
    uint8_t color;       ///< video_hud_color
    uint8_t anchor;      ///< video_anchor
    uint8_t glyph;       ///< Glyph index (character code - VIDEO_HUD_FIRST_GLYPH)
    uint8_t rgba[4];     ///< Colour for VIDEO_HUD_CUSTOM, straight alpha
} video_hud_item;

/**
 * @brief The HUD font as a signed distance field: sharp letters at any size (hud_font.h makes one).
 * @details One cell per glyph, in rows of cols cells. A texel is 0.5 on the edge of a letter, more inside;
 *          `spread` texels away from the edge it reaches 0 or 1.
 */
typedef struct video_hud_font {
    int glyph_w, glyph_h; ///< Font cell in font pixels
    int scale;            ///< Texels per font pixel
    int pad;              ///< Font pixels of distance field around a cell
    int cell_w, cell_h;   ///< Texels: (glyph + 2 * pad) * scale
    int cols;
    int count;
    int atlas_w, atlas_h;
    float spread; ///< Texels from the edge to 0 or 1
    uint8_t *texels;
    uint32_t id; ///< Different for every font made: renderers upload the texels again when it changes
} video_hud_font;

typedef struct video_hud {
    const video_hud_font *font; ///< NULL: no letters
    int count;
    video_hud_item items[VIDEO_HUD_MAX_ITEMS];
} video_hud;

#endif // VIDEO_HUD_H
