#include "utils/scale2x.h"

// Neighbours outside the image count as the pixel itself.
static uint8_t at(const uint8_t *src, int w, int h, int x, int y, uint8_t self) {
    if(x < 0 || y < 0 || x >= w || y >= h) {
        return self;
    }
    return src[y * w + x];
}

void scale2x(const uint8_t *src, int w, int h, uint8_t *dst) {
    const int dw = w * 2;
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++) {
            const uint8_t e = src[y * w + x];
            const uint8_t b = at(src, w, h, x, y - 1, e); // above
            const uint8_t d = at(src, w, h, x - 1, y, e); // left
            const uint8_t f = at(src, w, h, x + 1, y, e); // right
            const uint8_t hh = at(src, w, h, x, y + 1, e); // below

            uint8_t e0 = e, e1 = e, e2 = e, e3 = e;
            if(b != hh && d != f) {
                e0 = d == b ? d : e;
                e1 = b == f ? f : e;
                e2 = d == hh ? d : e;
                e3 = hh == f ? f : e;
            }
            uint8_t *out = dst + (y * 2) * dw + x * 2;
            out[0] = e0;
            out[1] = e1;
            out[dw] = e2;
            out[dw + 1] = e3;
        }
    }
}
