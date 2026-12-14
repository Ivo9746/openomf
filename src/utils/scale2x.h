/**
 * @file scale2x.h
 * @brief Scale2x (AdvMAME2x) pixel-art upscaling of palette-indexed images.
 * @details Doubles an image while keeping hard edges and diagonal lines: every output pixel is either the source
 *          pixel or one of its four neighbours, so no new palette indices (and no new transparency) appear.
 *          Applied twice it gives 4x. Used for the automatic placeholder HD pack.
 * @copyright MIT License
 */

#ifndef SCALE2X_H
#define SCALE2X_H

#include <stdint.h>

/**
 * @brief Scale an image of w x h indices to 2w x 2h.
 * @param dst Room for 4 * w * h indices; must not overlap src
 */
void scale2x(const uint8_t *src, int w, int h, uint8_t *dst);

#endif // SCALE2X_H
