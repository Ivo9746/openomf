#include "resources/hd_art_check.h"
#include <math.h>
#include <stdlib.h>

int hd_art_width(const hd_art_geometry *g) {
    return (g->w + g->bleed[0] + g->bleed[2]) * g->scale;
}

int hd_art_height(const hd_art_geometry *g) {
    return (g->h + g->bleed[1] + g->bleed[3]) * g->scale;
}

static bool texel_covered(const uint8_t *rgba, int aw, int x, int y) {
    return rgba[((size_t)y * (size_t)aw + (size_t)x) * 4 + 3] >= 128;
}

void hd_art_coverage(const hd_art_geometry *g, const uint8_t *rgba, bool *out) {
    const int s = g->scale;
    const int aw = hd_art_width(g);
    for(int y = 0; y < g->h; y++) {
        for(int x = 0; x < g->w; x++) {
            int covered = 0;
            for(int by = 0; by < s; by++) {
                for(int bx = 0; bx < s; bx++) {
                    covered += texel_covered(rgba, aw, (x + g->bleed[0]) * s + bx, (y + g->bleed[1]) * s + by);
                }
            }
            out[y * g->w + x] = covered * 2 >= s * s;
        }
    }
}

double hd_art_silhouette_difference(const hd_art_geometry *g, const uint8_t *pixels, const uint8_t *rgba) {
    const int n = g->w * g->h;
    if(n <= 0) {
        return 0.0;
    }
    bool *art = malloc(sizeof(bool) * (size_t)n);
    hd_art_coverage(g, rgba, art);
    int differ = 0, opaque = 0;
    for(int p = 0; p < n; p++) {
        const bool orig = pixels[p] != 0;
        opaque += orig;
        differ += orig != art[p];
    }
    free(art);
    return opaque > 0 ? (double)differ / opaque : (differ > 0 ? 1.0 : 0.0);
}

// A grid of cells over the art's area: the share of each cell the art covers (art) and the original's coverage
// (orig, 0 or 1). Cells outside the grid are empty in both.
typedef struct grid {
    int w, h;
    float *art;
    float *orig;
} grid;

static float cell(const float *values, const grid *gr, int x, int y) {
    if(x < 0 || y < 0 || x >= gr->w || y >= gr->h) {
        return 0.0f;
    }
    return values[y * gr->w + x];
}

// Uncovered or extra area with the art moved by (-dx, -dy) cells, in cells.
static double mismatch(const grid *gr, int dx, int dy) {
    // Every cell where the original or the moved art can be
    double sum = 0.0;
    for(int y = -abs(dy); y < gr->h + abs(dy); y++) {
        for(int x = -abs(dx); x < gr->w + abs(dx); x++) {
            sum += fabsf(cell(gr->art, gr, x + dx, y + dy) - cell(gr->orig, gr, x, y));
        }
    }
    return sum;
}

// Grid of 1 / cells_per_pixel original pixels: cells_per_pixel 1 or 2.
static void grid_build(grid *gr, const hd_art_geometry *g, const uint8_t *pixels, const uint8_t *rgba,
                       int cells_per_pixel) {
    const int c = cells_per_pixel;
    const int s = g->scale;
    const int aw = hd_art_width(g);
    gr->w = (g->w + g->bleed[0] + g->bleed[2]) * c;
    gr->h = (g->h + g->bleed[1] + g->bleed[3]) * c;
    gr->art = calloc((size_t)gr->w * (size_t)gr->h, sizeof(float));
    gr->orig = calloc((size_t)gr->w * (size_t)gr->h, sizeof(float));
    for(int y = 0; y < gr->h; y++) {
        const int ty0 = y * s / c;
        const int ty1 = (y + 1) * s / c > ty0 ? (y + 1) * s / c : ty0 + 1;
        for(int x = 0; x < gr->w; x++) {
            const int tx0 = x * s / c;
            const int tx1 = (x + 1) * s / c > tx0 ? (x + 1) * s / c : tx0 + 1;
            int covered = 0;
            for(int ty = ty0; ty < ty1; ty++) {
                for(int tx = tx0; tx < tx1; tx++) {
                    covered += texel_covered(rgba, aw, tx, ty);
                }
            }
            gr->art[y * gr->w + x] = (float)covered / (float)((ty1 - ty0) * (tx1 - tx0));
            const int ox = x / c - g->bleed[0];
            const int oy = y / c - g->bleed[1];
            if(ox >= 0 && oy >= 0 && ox < g->w && oy < g->h && pixels[oy * g->w + ox] != 0) {
                gr->orig[y * gr->w + x] = 1.0f;
            }
        }
    }
}

static void grid_free(grid *gr) {
    free(gr->art);
    free(gr->orig);
}

void hd_art_find_anchor(const hd_art_geometry *g, const uint8_t *pixels, const uint8_t *rgba, hd_art_anchor *out) {
    out->dx2 = out->dy2 = 0;
    out->mismatch = out->best = 0.0;
    out->clear = false;
    if(g->w <= 0 || g->h <= 0 || g->scale < 1) {
        return;
    }
    // Whole pixels first, then the half pixels around the best of those
    grid whole, half;
    grid_build(&whole, g, pixels, rgba, 1);
    grid_build(&half, g, pixels, rgba, 2);
    const double zero = mismatch(&half, 0, 0) / 4.0;
    double best = zero;
    int bx = 0, by = 0;
    const int r = HD_ART_ANCHOR_SEARCH / 2;
    double best_whole = mismatch(&whole, 0, 0);
    // Nearest shifts first, so that a tie keeps the smaller shift
    for(int d = 1; d <= r; d++) {
        for(int dy = -d; dy <= d; dy++) {
            for(int dx = -d; dx <= d; dx++) {
                if(abs(dx) != d && abs(dy) != d) {
                    continue;
                }
                const double m = mismatch(&whole, dx, dy);
                if(m < best_whole) {
                    best_whole = m;
                    bx = dx * 2;
                    by = dy * 2;
                }
            }
        }
    }
    const int cx = bx, cy = by;
    if(cx != 0 || cy != 0) {
        best = mismatch(&half, cx, cy) / 4.0;
    }
    for(int dy = cy - 1; dy <= cy + 1; dy++) {
        for(int dx = cx - 1; dx <= cx + 1; dx++) {
            if((dx == cx && dy == cy) || abs(dx) > HD_ART_ANCHOR_SEARCH || abs(dy) > HD_ART_ANCHOR_SEARCH) {
                continue;
            }
            const double m = mismatch(&half, dx, dy) / 4.0;
            const bool nearer = abs(dx) + abs(dy) < abs(bx) + abs(by);
            if(m < best || (m == best && nearer)) {
                best = m;
                bx = dx;
                by = dy;
            }
        }
    }
    grid_free(&whole);
    grid_free(&half);

    out->mismatch = zero;
    out->best = zero;
    if(bx == 0 && by == 0) {
        return;
    }
    const int reach = abs(bx) > abs(by) ? abs(bx) : abs(by);
    const double needed = reach == 1 ? 0.75 : 0.8;
    if(zero >= 1.0 && best < zero * needed) {
        out->dx2 = bx;
        out->dy2 = by;
        out->best = best;
        out->clear = true;
    }
}

void hd_art_check_normals(const uint8_t *normal, const uint8_t *rgba, int count, hd_art_normals *out) {
    out->texels = 0;
    out->bad = 0;
    for(int i = 0; i < count; i++) {
        if(rgba[i * 4 + 3] < 128) {
            continue;
        }
        out->texels++;
        const float nx = normal[i * 4 + 0] / 127.5f - 1.0f;
        const float ny = normal[i * 4 + 1] / 127.5f - 1.0f;
        const float nz = normal[i * 4 + 2] / 127.5f - 1.0f;
        const float len2 = nx * nx + ny * ny + nz * nz;
        if(len2 < 0.75f * 0.75f || len2 > 1.25f * 1.25f || nz < -0.05f) {
            out->bad++;
        }
    }
}
