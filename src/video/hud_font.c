#include "video/hud_font.h"
#include "utils/allocator.h"

#include <math.h>
#include <string.h>

#define NO_FEATURE 1e20f

static uint32_t next_font_id = 1;

// Squared distance transform of one row or column (Felzenszwalb and Huttenlocher): d[q] = min over p of
// (q - p)^2 + f[p].
static float parabola_cross(const float *f, int q, int p) {
    return ((f[q] + (float)(q * q)) - (f[p] + (float)(p * p))) / (float)(2 * q - 2 * p);
}

static void distance_1d(const float *f, int n, float *d, int *v, float *z) {
    int k = 0;
    v[0] = 0;
    z[0] = -INFINITY;
    z[1] = INFINITY;
    for(int q = 1; q < n; q++) {
        float s = parabola_cross(f, q, v[k]);
        while(s <= z[k]) {
            k--;
            s = parabola_cross(f, q, v[k]);
        }
        k++;
        v[k] = q;
        z[k] = s;
        z[k + 1] = INFINITY;
    }
    k = 0;
    for(int q = 0; q < n; q++) {
        while(z[k + 1] < (float)q) {
            k++;
        }
        const float dq = (float)(q - v[k]);
        d[q] = dq * dq + f[v[k]];
    }
}

// Squared distance from every texel to the nearest texel where grid == want.
static void distance_2d(const uint8_t *grid, uint8_t want, int w, int h, float *out, float *f, float *d, int *v,
                        float *z) {
    for(int x = 0; x < w; x++) {
        for(int y = 0; y < h; y++) {
            f[y] = grid[y * w + x] == want ? 0.0f : NO_FEATURE;
        }
        distance_1d(f, h, d, v, z);
        for(int y = 0; y < h; y++) {
            out[y * w + x] = d[y];
        }
    }
    for(int y = 0; y < h; y++) {
        memcpy(f, out + y * w, sizeof(float) * (size_t)w);
        distance_1d(f, w, d, v, z);
        memcpy(out + y * w, d, sizeof(float) * (size_t)w);
    }
}

bool hud_font_build(video_hud_font *font, int glyph_w, int glyph_h, int count, const uint8_t *bits) {
    memset(font, 0, sizeof(*font));
    if(glyph_w <= 0 || glyph_h <= 0 || glyph_w > 64 || glyph_h > 64 || count <= 0 || count > 1024 || bits == NULL) {
        return false;
    }
    font->glyph_w = glyph_w;
    font->glyph_h = glyph_h;
    font->scale = HUD_FONT_SCALE;
    font->pad = HUD_FONT_PAD;
    font->cell_w = (glyph_w + 2 * HUD_FONT_PAD) * HUD_FONT_SCALE;
    font->cell_h = (glyph_h + 2 * HUD_FONT_PAD) * HUD_FONT_SCALE;
    font->cols = 16;
    font->count = count;
    font->atlas_w = font->cols * font->cell_w;
    font->atlas_h = ((count + font->cols - 1) / font->cols) * font->cell_h;
    font->spread = (float)(HUD_FONT_PAD * HUD_FONT_SCALE);
    font->texels = omf_calloc((size_t)font->atlas_w * (size_t)font->atlas_h, 1);
    font->id = next_font_id++;

    const int cw = font->cell_w;
    const int ch = font->cell_h;
    const int longest = cw > ch ? cw : ch;
    uint8_t *grid = omf_calloc((size_t)(cw * ch), 1);
    float *to_ink = omf_calloc((size_t)(cw * ch), sizeof(float));
    float *to_empty = omf_calloc((size_t)(cw * ch), sizeof(float));
    float *f = omf_calloc((size_t)longest, sizeof(float));
    float *d = omf_calloc((size_t)longest, sizeof(float));
    int *v = omf_calloc((size_t)longest, sizeof(int));
    float *z = omf_calloc((size_t)longest + 1, sizeof(float));

    for(int g = 0; g < count; g++) {
        const uint8_t *glyph = bits + (size_t)g * (size_t)(glyph_w * glyph_h);
        bool any_ink = false;
        for(int ty = 0; ty < ch; ty++) {
            for(int tx = 0; tx < cw; tx++) {
                const int px = tx / HUD_FONT_SCALE - HUD_FONT_PAD;
                const int py = ty / HUD_FONT_SCALE - HUD_FONT_PAD;
                const bool ink = px >= 0 && py >= 0 && px < glyph_w && py < glyph_h && glyph[py * glyph_w + px] != 0;
                grid[ty * cw + tx] = ink ? 1 : 0;
                any_ink |= ink;
            }
        }
        uint8_t *cell = font->texels + (size_t)(g / font->cols) * (size_t)ch * (size_t)font->atlas_w +
                        (size_t)(g % font->cols) * (size_t)cw;
        if(!any_ink) {
            continue; // all 0: nothing within reach
        }
        distance_2d(grid, 1, cw, ch, to_ink, f, d, v, z);
        distance_2d(grid, 0, cw, ch, to_empty, f, d, v, z);
        for(int ty = 0; ty < ch; ty++) {
            for(int tx = 0; tx < cw; tx++) {
                const int i = ty * cw + tx;
                // Texel centres: the edge lies half a texel past the last texel of either side.
                const float signed_distance = grid[i] ? sqrtf(to_empty[i]) - 0.5f : -(sqrtf(to_ink[i]) - 0.5f);
                float value = 0.5f + signed_distance / (2.0f * font->spread);
                value = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
                cell[(size_t)ty * (size_t)font->atlas_w + (size_t)tx] = (uint8_t)(value * 255.0f + 0.5f);
            }
        }
    }

    omf_free(grid);
    omf_free(to_ink);
    omf_free(to_empty);
    omf_free(f);
    omf_free(d);
    omf_free(v);
    omf_free(z);
    return true;
}

uint8_t hud_font_texel(const video_hud_font *font, int glyph, int x, int y) {
    if(font->texels == NULL || glyph < 0 || glyph >= font->count || x < 0 || y < 0 || x >= font->cell_w ||
       y >= font->cell_h) {
        return 0;
    }
    const size_t row = (size_t)(glyph / font->cols) * (size_t)font->cell_h + (size_t)y;
    const size_t col = (size_t)(glyph % font->cols) * (size_t)font->cell_w + (size_t)x;
    return font->texels[row * (size_t)font->atlas_w + col];
}

void hud_font_free(video_hud_font *font) {
    omf_free(font->texels);
    memset(font, 0, sizeof(*font));
}
