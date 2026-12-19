/*
 * Automatic HD art from an original image (hdtool remaster): the steps of the 320x200 pixels become smooth lines and
 * the colours in between flow into each other, while edges stay sharp. No new detail: what the original does not show,
 * this does not invent. Original code; the method is coherence-enhancing filtering (smooth along the edges, sharpen
 * across them), with the result corrected against the original after every step, so that shapes and small details stay
 * where they were.
 */
#ifndef HDTOOL_REMASTER_H
#define HDTOOL_REMASTER_H

#include <stdbool.h>
#include <stdint.h>

// Channels of an image: coverage, colour (times the coverage), colormask (times the coverage)
#define REMASTER_CHANNELS 7

typedef struct remaster_options {
    int iterations; // smoothing and sharpening steps
    float along;    // smoothing along edges, in original pixels
    float across;   // reach of the sharpening across edges, in original pixels
    bool opaque;    // a background: no transparent surroundings, and its texture is kept
} remaster_options;

remaster_options remaster_sprite_options(void);
remaster_options remaster_background_options(void);

/**
 * Scales an image up.
 * @param src w * h * REMASTER_CHANNELS values of 0 to 1
 * @param scale 2, 4 or 8
 * @return (w * scale) * (h * scale) * REMASTER_CHANNELS values; free with free()
 */
float *remaster_image(const float *src, int w, int h, int scale, const remaster_options *options);

/**
 * Normal map from the art: every part rounded off towards its own edges, with relief from the shading.
 * @param art w * h * REMASTER_CHANNELS values from remaster_image()
 * @param out w * h RGBA: normal * 0.5 + 0.5 (green points up), and the coverage
 */
void remaster_normals(const float *art, int w, int h, int scale, uint8_t *out);

#endif // HDTOOL_REMASTER_H
