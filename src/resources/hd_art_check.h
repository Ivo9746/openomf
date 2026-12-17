/**
 * @file hd_art_check.h
 * @brief Checks of HD art against the original frame it replaces: silhouette, anchor and normal map.
 * @details Used by hdtool validate (the exit gate per asset, docs/hd-remaster/22-phase11-results.md), the art viewer
 *          and the unit tests. The art covers the original image, extended by the bleed, at `scale` art texels per
 *          original pixel. A texel counts as covered when its alpha is at least 128. Pure functions: no files, no
 *          state.
 * @copyright MIT License
 */

#ifndef HD_ART_CHECK_H
#define HD_ART_CHECK_H

#include <stdbool.h>
#include <stdint.h>

/** @brief How the art lies over the original image. */
typedef struct hd_art_geometry {
    int w, h;     ///< Original size in pixels
    int scale;    ///< Art texels per original pixel
    int bleed[4]; ///< Extra original pixels the art covers: left, top, right, bottom
} hd_art_geometry;

/** @brief Art size in texels for a geometry. */
int hd_art_width(const hd_art_geometry *g);
int hd_art_height(const hd_art_geometry *g);

/**
 * @brief Whether the art covers each original pixel: the art block over the pixel is at least half covered.
 * @param out w * h values, row by row
 */
void hd_art_coverage(const hd_art_geometry *g, const uint8_t *rgba, bool *out);

/**
 * @brief Share of the original's opaque pixels whose coverage differs (covered in one and not in the other).
 * @param pixels Original palette indices, w * h; 0 is transparent
 * @return 0 for the same silhouette; can be above 1 when the art covers much more than the original
 */
double hd_art_silhouette_difference(const hd_art_geometry *g, const uint8_t *pixels, const uint8_t *rgba);

#define HD_ART_ANCHOR_SEARCH 6 ///< Largest shift tried, in half original pixels (3 pixels)

/** @brief Where the art's silhouette lines up best with the original's. */
typedef struct hd_art_anchor {
    int dx2, dy2;    ///< The art is drawn this far off, in half original pixels (positive: right, down)
    double mismatch; ///< Uncovered or extra area at the anchor as drawn, in original pixels
    double best;     ///< The same at the best shift
    bool clear;      ///< The best shift fits clearly better than none (else dx2 = dy2 = 0)
} hd_art_anchor;

/**
 * @brief Finds the shift of the art that best fits the original's silhouette, to the half pixel.
 * @details The art is compared with the original on a grid of half original pixels, at every shift up to
 *          HD_ART_ANCHOR_SEARCH half pixels each way. A shift counts only when it reduces the mismatch by more than a
 *          fifth (a quarter for half a pixel): art that goes beyond the outline on purpose has no clear best shift,
 *          art drawn off its anchor has.
 */
void hd_art_find_anchor(const hd_art_geometry *g, const uint8_t *pixels, const uint8_t *rgba, hd_art_anchor *out);

/** @brief Result of a normal map check. */
typedef struct hd_art_normals {
    int texels; ///< Covered texels of the art
    int bad;    ///< Of those, normals that are not unit length (±25%) or point away from the viewer
} hd_art_normals;

/**
 * @brief Checks a normal map (RGB = normal * 0.5 + 0.5, as the renderer reads it) where the art is covered.
 * @param normal Normal map, count texels RGBA
 * @param rgba Art, count texels RGBA
 */
void hd_art_check_normals(const uint8_t *normal, const uint8_t *rgba, int count, hd_art_normals *out);

#endif // HD_ART_CHECK_H
