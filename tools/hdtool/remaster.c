#include "remaster.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define CH REMASTER_CHANNELS
#define BORDER 3      // original pixels around the image while filtering
#define SUPERSAMPLE 2 // filtered at twice the scale asked for, so that edges come out anti-aliased
#define BLUR_MAX 64

static float clampf1(float v) {
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// How an edge between two colours is seen: brightness, and transparent is darker than any colour
static float guide_value(const float *px) {
    return 0.35f * px[0] + 0.65f * (0.30f * px[1] + 0.55f * px[2] + 0.15f * px[3]);
}

// ---------------------------------------------------------------------------------------------------------------
// Scaling

// Cubic B-spline weights of the four pixels around a position with fraction t
static void bspline(float t, float *w) {
    const float s = 1.0f - t;
    w[0] = s * s * s / 6.0f;
    w[1] = (4.0f - 6.0f * t * t + 3.0f * t * t * t) / 6.0f;
    w[2] = (4.0f - 6.0f * s * s + 3.0f * s * s * s) / 6.0f;
    w[3] = t * t * t / 6.0f;
}

// Adds amount * src, scaled up smoothly, to dst
static void add_scaled_up(const float *src, int w, int h, int k, float amount, float *dst) {
    const int W = w * k, H = h * k;
    float *rows = malloc(sizeof(float) * (size_t)W * (size_t)h * CH);
    for(int x = 0; x < W; x++) {
        const float at = ((float)x + 0.5f) / (float)k - 0.5f;
        const int x0 = (int)floorf(at);
        float weight[4];
        bspline(at - (float)x0, weight);
        for(int y = 0; y < h; y++) {
            float *o = &rows[((size_t)y * W + x) * CH];
            memset(o, 0, sizeof(float) * CH);
            for(int i = 0; i < 4; i++) {
                const float *p = &src[((size_t)y * w + clampi(x0 - 1 + i, 0, w - 1)) * CH];
                for(int c = 0; c < CH; c++) {
                    o[c] += weight[i] * p[c];
                }
            }
        }
    }
    for(int y = 0; y < H; y++) {
        const float at = ((float)y + 0.5f) / (float)k - 0.5f;
        const int y0 = (int)floorf(at);
        float weight[4];
        bspline(at - (float)y0, weight);
        for(int i = 0; i < 4; i++) {
            const float *p = &rows[(size_t)clampi(y0 - 1 + i, 0, h - 1) * W * CH];
            float *o = &dst[(size_t)y * W * CH];
            const float f = amount * weight[i];
            for(int n = 0; n < W * CH; n++) {
                o[n] += f * p[n];
            }
        }
    }
    free(rows);
}

// Average of every k x k block
static void scale_down(const float *src, int w, int h, int k, float *dst) {
    const float f = 1.0f / (float)(k * k);
    memset(dst, 0, sizeof(float) * (size_t)w * (size_t)h * CH);
    for(int y = 0; y < h * k; y++) {
        for(int x = 0; x < w * k; x++) {
            const float *p = &src[((size_t)y * w * k + x) * CH];
            float *o = &dst[((size_t)(y / k) * w + x / k) * CH];
            for(int c = 0; c < CH; c++) {
                o[c] += f * p[c];
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Filters

// Gaussian blur of an image with n values per pixel, in place
static void blur(float *img, int w, int h, int n, float sigma) {
    const int r = clampi((int)ceilf(sigma * 2.5f), 1, BLUR_MAX);
    float kernel[2 * BLUR_MAX + 1];
    float sum = 0.0f;
    for(int i = -r; i <= r; i++) {
        kernel[i + r] = expf(-0.5f * (float)(i * i) / (sigma * sigma));
        sum += kernel[i + r];
    }
    for(int i = 0; i <= 2 * r; i++) {
        kernel[i] /= sum;
    }
    float *tmp = malloc(sizeof(float) * (size_t)w * (size_t)h * (size_t)n);
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++) {
            float *o = &tmp[((size_t)y * w + x) * n];
            for(int c = 0; c < n; c++) {
                o[c] = 0.0f;
            }
            for(int i = -r; i <= r; i++) {
                const float *p = &img[((size_t)y * w + clampi(x + i, 0, w - 1)) * n];
                for(int c = 0; c < n; c++) {
                    o[c] += kernel[i + r] * p[c];
                }
            }
        }
    }
    memset(img, 0, sizeof(float) * (size_t)w * (size_t)h * (size_t)n);
    for(int y = 0; y < h; y++) {
        float *o = &img[(size_t)y * w * n];
        for(int i = -r; i <= r; i++) {
            const float *p = &tmp[(size_t)clampi(y + i, 0, h - 1) * w * n];
            const float f = kernel[i + r];
            for(int m = 0; m < w * n; m++) {
                o[m] += f * p[m];
            }
        }
    }
    free(tmp);
}

// The value between pixels: bilinear, n values per pixel
static void sample(const float *img, int w, int h, int n, float x, float y, float *out) {
    x = x < 0.0f ? 0.0f : (x > (float)(w - 1) ? (float)(w - 1) : x);
    y = y < 0.0f ? 0.0f : (y > (float)(h - 1) ? (float)(h - 1) : y);
    const int x0 = (int)x, y0 = (int)y;
    const int x1 = x0 + 1 < w ? x0 + 1 : x0, y1 = y0 + 1 < h ? y0 + 1 : y0;
    const float fx = x - (float)x0, fy = y - (float)y0;
    const float a = (1.0f - fx) * (1.0f - fy), b = fx * (1.0f - fy), c = (1.0f - fx) * fy, d = fx * fy;
    const float *p00 = &img[((size_t)y0 * w + x0) * n], *p10 = &img[((size_t)y0 * w + x1) * n];
    const float *p01 = &img[((size_t)y1 * w + x0) * n], *p11 = &img[((size_t)y1 * w + x1) * n];
    for(int i = 0; i < n; i++) {
        out[i] = a * p00[i] + b * p10[i] + c * p01[i] + d * p11[i];
    }
}

// Direction of the edges: per pixel the unit vector along the edge, and how clear the direction is (0 to 1)
static float *edge_flow(const float *img, int w, int h, float sigma) {
    float *t = malloc(sizeof(float) * (size_t)w * (size_t)h * 3);
    for(int y = 0; y < h; y++) {
        const int yu = y > 0 ? y - 1 : y, yd = y < h - 1 ? y + 1 : y;
        for(int x = 0; x < w; x++) {
            const int xl = x > 0 ? x - 1 : x, xr = x < w - 1 ? x + 1 : x;
            const float *l = &img[((size_t)y * w + xl) * CH], *r = &img[((size_t)y * w + xr) * CH];
            const float *u = &img[((size_t)yu * w + x) * CH], *d = &img[((size_t)yd * w + x) * CH];
            float xx = 0.0f, xy = 0.0f, yy = 0.0f;
            for(int c = 0; c < CH; c++) {
                const float f = c == 0 ? 1.0f : 0.35f;
                const float gx = r[c] - l[c], gy = d[c] - u[c];
                xx += f * gx * gx;
                xy += f * gx * gy;
                yy += f * gy * gy;
            }
            float *o = &t[((size_t)y * w + x) * 3];
            o[0] = xx;
            o[1] = xy;
            o[2] = yy;
        }
    }
    blur(t, w, h, 3, sigma);
    for(size_t p = 0; p < (size_t)w * (size_t)h; p++) {
        float *o = &t[p * 3];
        const float xx = o[0], xy = o[1], yy = o[2];
        const float diff = sqrtf((xx - yy) * (xx - yy) + 4.0f * xy * xy);
        const float major = 0.5f * (xx + yy + diff), minor = 0.5f * (xx + yy - diff);
        // Along the edge: across the direction of the largest change
        float tx = major - xx, ty = -xy;
        if(fabsf(tx) + fabsf(ty) < 1e-9f) {
            tx = xx >= yy ? 0.0f : 1.0f;
            ty = xx >= yy ? 1.0f : 0.0f;
        }
        const float len = sqrtf(tx * tx + ty * ty);
        o[0] = tx / len;
        o[1] = ty / len;
        o[2] = major + minor > 1e-7f ? (major - minor) / (major + minor) : 0.0f;
    }
    return t;
}

// Smooths along the edges, over a gaussian of sigma pixels where their direction is clear
static void smooth_along(const float *img, const float *flow, int w, int h, float sigma, float *out) {
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++) {
            const size_t p = (size_t)y * w + x;
            const float s = sigma * flow[p * 3 + 2];
            float *o = &out[p * CH];
            memcpy(o, &img[p * CH], sizeof(float) * CH);
            if(s < 0.3f) {
                continue;
            }
            float total = 1.0f;
            const int steps = (int)ceilf(2.0f * s);
            for(int side = -1; side <= 1; side += 2) {
                float px = (float)x, py = (float)y;
                float dx = (float)side * flow[p * 3], dy = (float)side * flow[p * 3 + 1];
                for(int i = 1; i <= steps; i++) {
                    px += dx;
                    py += dy;
                    if(px < 0.0f || py < 0.0f || px > (float)(w - 1) || py > (float)(h - 1)) {
                        break;
                    }
                    float v[CH];
                    sample(img, w, h, CH, px, py, v);
                    const float f = expf(-0.5f * (float)(i * i) / (s * s));
                    for(int c = 0; c < CH; c++) {
                        o[c] += f * v[c];
                    }
                    total += f;
                    // Follow the edge, in the same sense
                    const float *t = &flow[((size_t)(int)(py + 0.5f) * w + (int)(px + 0.5f)) * 3];
                    const float turn = t[0] * dx + t[1] * dy < 0.0f ? -1.0f : 1.0f;
                    dx = turn * t[0];
                    dy = turn * t[1];
                }
            }
            for(int c = 0; c < CH; c++) {
                o[c] /= total;
            }
        }
    }
}

// Sharpens across the edges: each pixel takes the colour of the side of the edge it is on
static void sharpen_across(const float *img, const float *flow, int w, int h, float sigma, float reach, float *out) {
    float *guide = malloc(sizeof(float) * (size_t)w * (size_t)h);
    for(size_t p = 0; p < (size_t)w * (size_t)h; p++) {
        guide[p] = guide_value(&img[p * CH]);
    }
    float *soft = malloc(sizeof(float) * (size_t)w * (size_t)h);
    memcpy(soft, guide, sizeof(float) * (size_t)w * (size_t)h);
    blur(soft, w, h, 1, sigma);
    const int steps = (int)ceilf(reach);
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++) {
            const size_t p = (size_t)y * w + x;
            const float gx = -flow[p * 3 + 1], gy = flow[p * 3];
            float *o = &out[p * CH];
            memcpy(o, &img[p * CH], sizeof(float) * CH);
            float ahead, behind;
            sample(soft, w, h, 1, (float)x + gx * sigma, (float)y + gy * sigma, &ahead);
            sample(soft, w, h, 1, (float)x - gx * sigma, (float)y - gy * sigma, &behind);
            const float bend = ahead + behind - 2.0f * soft[p];
            const float amount = clampf1((fabsf(bend) - 0.002f) / 0.01f);
            if(amount <= 0.0f) {
                continue;
            }
            // Bending up: the dark side, take the darkest colour across the edge; bending down: the brightest
            const float sense = bend > 0.0f ? -1.0f : 1.0f;
            float best = guide[p] * sense, bx = (float)x, by = (float)y;
            for(int i = -steps; i <= steps; i++) {
                const float at = reach * (float)i / (float)steps;
                float v;
                sample(guide, w, h, 1, (float)x + gx * at, (float)y + gy * at, &v);
                if(v * sense > best) {
                    best = v * sense;
                    bx = (float)x + gx * at;
                    by = (float)y + gy * at;
                }
            }
            float v[CH];
            sample(img, w, h, CH, bx, by, v);
            for(int c = 0; c < CH; c++) {
                o[c] += amount * (v[c] - o[c]);
            }
        }
    }
    free(soft);
    free(guide);
}

// ---------------------------------------------------------------------------------------------------------------

remaster_options remaster_sprite_options(void) {
    const remaster_options o = {4, 1.3f, 0.45f, false};
    return o;
}

remaster_options remaster_background_options(void) {
    const remaster_options o = {2, 0.6f, 0.3f, true};
    return o;
}

float *remaster_image(const float *src, int w, int h, int scale, const remaster_options *options) {
    // With a border: transparent, or the edge pixels of a background
    const int bw = w + 2 * BORDER, bh = h + 2 * BORDER;
    const int k = scale * SUPERSAMPLE;
    const int W = bw * k, H = bh * k;
    const size_t small = (size_t)bw * (size_t)bh * CH, large = (size_t)W * (size_t)H * CH;
    float *low = calloc(small, sizeof(float));
    for(int y = 0; y < bh; y++) {
        for(int x = 0; x < bw; x++) {
            const int sx = x - BORDER, sy = y - BORDER;
            const bool inside = sx >= 0 && sy >= 0 && sx < w && sy < h;
            if(inside || options->opaque) {
                memcpy(&low[((size_t)y * bw + x) * CH],
                       &src[((size_t)clampi(sy, 0, h - 1) * w + clampi(sx, 0, w - 1)) * CH], sizeof(float) * CH);
            }
        }
    }
    float *img = calloc(large, sizeof(float));
    float *next = malloc(sizeof(float) * large);
    float *rest = malloc(sizeof(float) * small);
    add_scaled_up(low, bw, bh, k, 1.0f, img);
    for(int i = 0; i < options->iterations; i++) {
        // What the original shows and this does not: put it back
        for(int pass = 0; pass < 2; pass++) {
            scale_down(img, bw, bh, k, rest);
            for(size_t n = 0; n < small; n++) {
                rest[n] = low[n] - rest[n];
            }
            add_scaled_up(rest, bw, bh, k, 1.0f, img);
        }
        float *flow = edge_flow(img, W, H, 0.7f * (float)k);
        smooth_along(img, flow, W, H, options->along * (float)k, next);
        sharpen_across(next, flow, W, H, 0.45f * (float)k, options->across * (float)k, img);
        free(flow);
    }
    free(next);
    free(rest);
    free(low);

    // To the scale asked for, without the border
    float *out = calloc((size_t)(w * scale) * (size_t)(h * scale) * CH, sizeof(float));
    const float f = 1.0f / (float)(SUPERSAMPLE * SUPERSAMPLE);
    for(int y = 0; y < h * k; y++) {
        for(int x = 0; x < w * k; x++) {
            const float *p = &img[((size_t)(y + BORDER * k) * W + (x + BORDER * k)) * CH];
            float *o = &out[((size_t)(y / SUPERSAMPLE) * (w * scale) + x / SUPERSAMPLE) * CH];
            // A clear outline: coverage near none or all becomes none or all
            const float in = clampf1(p[0]);
            const float t = clampf1((in - 0.3f) / 0.4f);
            const float coverage = t * t * (3.0f - 2.0f * t);
            const float part = in > 0.0f ? f * coverage / in : 0.0f;
            for(int c = 0; c < CH; c++) {
                o[c] += part * (p[c] < 0.0f ? 0.0f : (p[c] > in ? in : p[c]));
            }
        }
    }
    free(img);
    return out;
}

void remaster_normals(const float *art, int w, int h, int scale, uint8_t *out) {
    const size_t n = (size_t)w * (size_t)h;
    float *height = malloc(sizeof(float) * n), *wide = malloc(sizeof(float) * n), *shade = malloc(sizeof(float) * n);
    for(size_t p = 0; p < n; p++) {
        const float *px = &art[p * CH];
        height[p] = wide[p] = px[0];
        shade[p] = guide_value(px);
    }
    blur(height, w, h, 1, 1.1f * (float)scale);
    blur(wide, w, h, 1, 3.0f * (float)scale);
    blur(shade, w, h, 1, 0.45f * (float)scale);
    for(size_t p = 0; p < n; p++) {
        height[p] = (2.2f * height[p] + 5.0f * wide[p] + 2.0f * shade[p]) * (float)scale;
    }
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++) {
            const size_t p = (size_t)y * w + x;
            const float hx = (height[x < w - 1 ? p + 1 : p] - height[x > 0 ? p - 1 : p]) * 0.5f;
            const float hy = (height[y < h - 1 ? p + w : p] - height[y > 0 ? p - w : p]) * 0.5f;
            const float len = sqrtf(hx * hx + hy * hy + 1.0f);
            out[p * 4 + 0] = (uint8_t)(clampf1(0.5f - 0.5f * hx / len) * 255.0f + 0.5f);
            out[p * 4 + 1] = (uint8_t)(clampf1(0.5f + 0.5f * hy / len) * 255.0f + 0.5f);
            out[p * 4 + 2] = (uint8_t)(clampf1(0.5f + 0.5f / len) * 255.0f + 0.5f);
            out[p * 4 + 3] = (uint8_t)(clampf1(art[p * CH]) * 255.0f + 0.5f);
        }
    }
    free(shade);
    free(wide);
    free(height);
}
