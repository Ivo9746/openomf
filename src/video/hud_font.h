/**
 * @file hud_font.h
 * @brief Makes the HUD font (video_hud.h): a signed distance field of a pixel font, so that the game's own letters
 *        stay sharp at any resolution.
 * @copyright MIT License
 */

#ifndef HUD_FONT_H
#define HUD_FONT_H

#include "video/video_hud.h"
#include <stdbool.h>
#include <stdint.h>

#define HUD_FONT_SCALE 8 // texels per font pixel
#define HUD_FONT_PAD 1   // font pixels of distance field around each glyph

/**
 * @brief Make a distance field font from glyph bitmaps.
 * @param font Filled in; free with hud_font_free()
 * @param glyph_w Glyph width in pixels
 * @param glyph_h Glyph height in pixels
 * @param count Number of glyphs
 * @param bits count * glyph_w * glyph_h bytes, row by row: not 0 = ink
 * @return false if the sizes are not valid
 */
bool hud_font_build(video_hud_font *font, int glyph_w, int glyph_h, int count, const uint8_t *bits);

/** @brief The distance field value (0..255) at a texel of a glyph's cell. */
uint8_t hud_font_texel(const video_hud_font *font, int glyph, int x, int y);

void hud_font_free(video_hud_font *font);

#endif // HUD_FONT_H
