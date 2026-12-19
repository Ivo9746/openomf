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
    float noise;    // smaller changes between original pixels than this are texture, and left alone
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
 * Scales a sprite up as the flat plates it was drawn from: straight edges and sharp corners in place of the steps of
 * the pixels (facets.c). Colours stay those of the original.
 * @param soft colours that differ less than this flow into each other (0 to 1)
 * @return as remaster_image()
 */
float *remaster_facets(const float *src, int w, int h, int scale, float soft);

#endif // HDTOOL_REMASTER_H
