#include "remaster.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// The image is a grid of cells, two to an original pixel each way. Where two cells differ there is a boundary; the
// boundaries are chains of grid points. Straight lines are fitted to every chain, the grid points move onto the
// lines, and every cell is filled in its new shape with its own colour. Lengths are in cells, if not said otherwise.

#define CH REMASTER_CHANNELS
#define CELLS 2       // per original pixel
#define BORDER 2      // original pixels around the image
#define SUPERSAMPLE 3 // per pixel of the result, each way
#define MAX_RUN 160   // points of a chain in one line
#define DEVIATION 1.2f
#define LINE_COST 4.0f
#define BEND_COST 0.15f

typedef struct point {
    float x, y;
} point;

typedef struct line {
    point at, dir; // a point on it, and the direction
} line;

typedef struct grid {
    int w, h;        // cells
    const float *px; // w * h * CH
    float *strength; // per point two cracks: to the right, and down; 0 = no boundary
    int8_t *through; // per point and direction: the direction a chain goes on in, -1 = it ends here
    uint8_t *done;   // per crack
    point *pos;      // per point: where it goes
    uint8_t *fixed;  // per point: on a boundary
} grid;

static const int dir_x[4] = {1, 0, -1, 0};
static const int dir_y[4] = {0, 1, 0, -1};

static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// How different two colours are: outlines before parts in another pilot colour before shades
static float difference(const float *a, const float *b) {
    float color = 0.0f, mask = 0.0f;
    for(int c = 1; c < 4; c++) {
        color = fmaxf(color, fabsf(a[c] - b[c]));
        mask = fmaxf(mask, fabsf(a[c + 3] - b[c + 3]));
    }
    return 4.0f * fabsf(a[0] - b[0]) + mask + color;
}

static bool same(const float *a, const float *b) {
    return memcmp(a, b, sizeof(float) * CH) == 0;
}

// ---------------------------------------------------------------------------------------------------------------
// Cells

// How many pixels around a crossing look like this one: the rarer colour is the line, the other what it lies on
static int count_like(const float *img, int w, int h, int x, int y, const float *like) {
    int n = 0;
    for(int j = y - 3; j < y + 3; j++) {
        for(int i = x - 3; i < x + 3; i++) {
            n += i >= 0 && j >= 0 && i < w && j < h && same(&img[((size_t)j * w + i) * CH], like);
        }
    }
    return n;
}

// Is this pixel on the outline?
static bool on_outline(const float *img, int w, int x, int y) {
    return img[((size_t)y * w + x - 1) * CH] <= 0.0f || img[((size_t)y * w + x + 1) * CH] <= 0.0f ||
           img[((size_t)(y - 1) * w + x) * CH] <= 0.0f || img[((size_t)(y + 1) * w + x) * CH] <= 0.0f;
}

// How many of the eight pixels around one have about its colour
static int count_alike(const float *img, int w, int h, int x, int y, float limit) {
    const float *p = &img[((size_t)y * w + x) * CH];
    int n = 0;
    for(int j = y - 1; j <= y + 1; j++) {
        for(int i = x - 1; i <= x + 1; i++) {
            n += (i != x || j != y) && i >= 0 && j >= 0 && i < w && j < h &&
                 difference(p, &img[((size_t)j * w + i) * CH]) < limit;
        }
    }
    return n;
}

// Is this pixel in a part of the image, not in a small detail? A dark rim along the outline is one pixel wide.
static bool is_part(const float *img, int w, int h, int x, int y) {
    const int alike = count_alike(img, w, h, x, y, 0.1f);
    return alike >= 3 || (alike == 2 && x > 0 && y > 0 && x < w - 1 && y < h - 1 && on_outline(img, w, x, y));
}

// The original softens some edges with a pixel in between the colours on both sides. Such a pixel is no part of its
// own: it goes to the nearest side (clean), or one half to each (halves: 0, or 1 + which way). On the outline it goes
// to the side that is on the outline too, so that a dark rim has no gaps. A loose pixel between two parts is a soft
// edge too when its colour is not in between: the 256 colours of the game had none that was. Lines are not loose, and
// a loose pixel within one part is a detail (a rivet).
static void split_soft_edges(const float *img, int w, int h, float *clean, uint8_t *halves) {
    static const int side_x[4] = {1, 0, 1, 1}, side_y[4] = {0, 1, 1, -1};
    for(int y = 1; y < h - 1; y++) {
        for(int x = 1; x < w - 1; x++) {
            const float *p = &img[((size_t)y * w + x) * CH];
            if(p[0] <= 0.0f) {
                continue;
            }
            if(count_alike(img, w, h, x, y, 0.04f) > 2) {
                continue;
            }
            const bool loose = count_alike(img, w, h, x, y, 0.1f) <= 1;
            int best = -1;
            float most = 0.2f;
            for(int d = 0; d < 4; d++) {
                const float *a = &img[((size_t)(y - side_y[d]) * w + x - side_x[d]) * CH];
                const float *b = &img[((size_t)(y + side_y[d]) * w + x + side_x[d]) * CH];
                bool between = a[0] > 0.0f && b[0] > 0.0f;
                for(int c = 1; c < CH && between && !loose; c++) {
                    between = p[c] >= fminf(a[c], b[c]) - 0.02f && p[c] <= fmaxf(a[c], b[c]) + 0.02f;
                }
                // Straight pairs before diagonal ones
                const float far_apart = difference(a, b) * (d < 2 ? 1.0f : 0.7f);
                if(between && far_apart > most && is_part(img, w, h, x - side_x[d], y - side_y[d]) &&
                   is_part(img, w, h, x + side_x[d], y + side_y[d])) {
                    most = far_apart;
                    best = d;
                }
            }
            if(best < 0) {
                continue;
            }
            const float *a = &img[((size_t)(y - side_y[best]) * w + x - side_x[best]) * CH];
            const float *b = &img[((size_t)(y + side_y[best]) * w + x + side_x[best]) * CH];
            const float to_a = difference(p, a), to_b = difference(p, b);
            const float part = to_b / (to_a + to_b); // how much of a is in it
            bool to_first = part >= 0.5f;
            if(on_outline(img, w, x, y)) {
                const int ax = x - side_x[best], ay = y - side_y[best], bx = x + side_x[best], by = y + side_y[best];
                const bool a_out = ax < 1 || ay < 1 || ax >= w - 1 || ay >= h - 1 || on_outline(img, w, ax, ay);
                const bool b_out = bx < 1 || by < 1 || bx >= w - 1 || by >= h - 1 || on_outline(img, w, bx, by);
                to_first = a_out != b_out ? a_out : to_first;
            } else if(best < 2 && part > 0.3f && part < 0.7f) {
                halves[(size_t)y * w + x] = (uint8_t)(1 + best);
            }
            memcpy(&clean[((size_t)y * w + x) * CH], to_first ? a : b, sizeof(float) * CH);
        }
    }
}

// Gives the halves of a soft edge pixel the colours beside it
static void fill_halves(const float *clean, const uint8_t *halves, int w, int h, float *cells) {
    for(int y = 1; y < h - 1; y++) {
        for(int x = 1; x < w - 1; x++) {
            const int way = halves[(size_t)y * w + x];
            for(int i = 0; i < CELLS * CELLS && way != 0; i++) {
                const int cx = i % CELLS, cy = i / CELLS;
                const int nx = x + (way == 1 ? (cx == 0 ? -1 : 1) : 0), ny = y + (way == 2 ? (cy == 0 ? -1 : 1) : 0);
                memcpy(&cells[((size_t)(y * CELLS + cy) * w * CELLS + x * CELLS + cx) * CH],
                       &clean[((size_t)ny * w + nx) * CH], sizeof(float) * CH);
            }
        }
    }
}

// Two cells to a pixel; where pixels touch at a corner only, the cells there connect them
static float *make_cells(const float *img, int w, int h) {
    const int cw = w * CELLS;
    float *cells = malloc(sizeof(float) * (size_t)cw * (size_t)h * CELLS * CH);
    for(int y = 0; y < h * CELLS; y++) {
        for(int x = 0; x < cw; x++) {
            memcpy(&cells[((size_t)y * cw + x) * CH], &img[((size_t)(y / CELLS) * w + x / CELLS) * CH],
                   sizeof(float) * CH);
        }
    }
    for(int y = 1; y < h; y++) {
        for(int x = 1; x < w; x++) {
            const float *a = &img[((size_t)(y - 1) * w + x - 1) * CH], *b = a + CH;
            const float *c = &img[((size_t)y * w + x - 1) * CH], *d = c + CH;
            const float down = difference(a, d), up = difference(b, c);
            const float across =
                fminf(fminf(difference(a, b), difference(a, c)), fminf(difference(d, b), difference(d, c)));
            if(across < 0.15f || fminf(down, up) > 0.5f * across) {
                continue;
            }
            bool down_wins = down < up;
            if(down <= 0.5f * across && up <= 0.5f * across) {
                down_wins = count_like(img, w, h, x, y, a) <= count_like(img, w, h, x, y, b);
            }
            // The two cells at the crossing that belong to the other pair
            float *one = &cells[((size_t)(y * CELLS - 1) * cw + x * CELLS - (down_wins ? 0 : 1)) * CH];
            float *two = &cells[((size_t)(y * CELLS) * cw + x * CELLS - (down_wins ? 1 : 0)) * CH];
            memcpy(one, down_wins ? a : b, sizeof(float) * CH);
            memcpy(two, down_wins ? d : c, sizeof(float) * CH);
        }
    }
    return cells;
}

// ---------------------------------------------------------------------------------------------------------------
// Boundaries

static size_t point_index(const grid *g, int x, int y) {
    return (size_t)y * (size_t)(g->w + 1) + (size_t)x;
}

// The crack that leaves a point in a direction
static size_t crack_index(const grid *g, int x, int y, int dir) {
    if(dir == 2) {
        x--;
    } else if(dir == 3) {
        y--;
    }
    return point_index(g, x, y) * 2 + (size_t)(dir & 1);
}

static float crack_strength(const grid *g, int x, int y, int dir) {
    const int tx = x + dir_x[dir], ty = y + dir_y[dir];
    if(tx < 0 || ty < 0 || tx > g->w || ty > g->h) {
        return 0.0f;
    }
    return g->strength[crack_index(g, x, y, dir)];
}

// How strong the boundary between two cells is: 0 = none
static float boundary(const float *a, const float *b) {
    return same(a, b) ? 0.0f : difference(a, b) + 1e-4f;
}

static void find_boundaries(grid *g) {
    for(int y = 0; y <= g->h; y++) {
        for(int x = 0; x <= g->w; x++) {
            float *s = &g->strength[point_index(g, x, y) * 2];
            if(x < g->w && y > 0 && y < g->h) {
                const float *a = &g->px[((size_t)(y - 1) * g->w + x) * CH], *b = &g->px[((size_t)y * g->w + x) * CH];
                s[0] = boundary(a, b);
            }
            if(y < g->h && x > 0 && x < g->w) {
                const float *a = &g->px[((size_t)y * g->w + x - 1) * CH], *b = a + CH;
                s[1] = boundary(a, b);
            }
        }
    }
    // Where more than two boundaries meet, the two strongest are one line and the others end on it
    for(int y = 0; y <= g->h; y++) {
        for(int x = 0; x <= g->w; x++) {
            int8_t *t = &g->through[point_index(g, x, y) * 4];
            int first = -1, second = -1;
            for(int d = 0; d < 4; d++) {
                t[d] = -1;
                const float s = crack_strength(g, x, y, d);
                if(s <= 0.0f) {
                    continue;
                }
                if(first < 0 || s > crack_strength(g, x, y, first)) {
                    second = first;
                    first = d;
                } else if(second < 0 || s > crack_strength(g, x, y, second)) {
                    second = d;
                }
            }
            if(second >= 0) {
                t[first] = (int8_t)second;
                t[second] = (int8_t)first;
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Lines

typedef struct sums {
    double x, y, xx, xy, yy;
} sums;

// The best line through points a to b - 1; returns the sum of the squared distances to it
static float fit_line(const sums *s, int a, int b, line *l) {
    const double n = b - a;
    const double mx = (s[b].x - s[a].x) / n, my = (s[b].y - s[a].y) / n;
    const double xx = (s[b].xx - s[a].xx) - n * mx * mx;
    const double xy = (s[b].xy - s[a].xy) - n * mx * my;
    const double yy = (s[b].yy - s[a].yy) - n * my * my;
    const double angle = 0.5 * atan2(2.0 * xy, xx - yy);
    l->at.x = (float)mx;
    l->at.y = (float)my;
    l->dir.x = (float)cos(angle);
    l->dir.y = (float)sin(angle);
    const double rest = 0.5 * (xx + yy) - sqrt(0.25 * (xx - yy) * (xx - yy) + xy * xy);
    return rest > 0.0 ? (float)rest : 0.0f;
}

static point project(const line *l, point p) {
    const float t = (p.x - l->at.x) * l->dir.x + (p.y - l->at.y) * l->dir.y;
    const point r = {l->at.x + t * l->dir.x, l->at.y + t * l->dir.y};
    return r;
}

static float distance(point a, point b) {
    return hypotf(a.x - b.x, a.y - b.y);
}

// Where two lines of a chain meet: their crossing, if that is near the point between them
static point corner(const line *a, const line *b, point p) {
    const point pa = project(a, p), pb = project(b, p);
    const point mean = {0.5f * (pa.x + pb.x), 0.5f * (pa.y + pb.y)};
    const float det = a->dir.x * b->dir.y - a->dir.y * b->dir.x;
    if(fabsf(det) < 0.05f) {
        return mean;
    }
    const float t = ((b->at.x - a->at.x) * b->dir.y - (b->at.y - a->at.y) * b->dir.x) / det;
    const point r = {a->at.x + t * a->dir.x, a->at.y + t * a->dir.y};
    return distance(r, p) <= 1.5f ? r : mean;
}

// Moves the points of one chain onto as few lines as follow it closely. p: n + 1 points, n cracks; a closed chain
// starts and ends at the same point.
static void straighten(const point *p, int n, bool closed, point *out) {
    sums *s = calloc((size_t)n + 1, sizeof(sums));
    point *mid = malloc(sizeof(point) * (size_t)n);
    for(int i = 0; i < n; i++) {
        mid[i].x = 0.5f * (p[i].x + p[i + 1].x);
        mid[i].y = 0.5f * (p[i].y + p[i + 1].y);
        s[i + 1].x = s[i].x + mid[i].x;
        s[i + 1].y = s[i].y + mid[i].y;
        s[i + 1].xx = s[i].xx + (double)mid[i].x * mid[i].x;
        s[i + 1].xy = s[i].xy + (double)mid[i].x * mid[i].y;
        s[i + 1].yy = s[i].yy + (double)mid[i].y * mid[i].y;
    }
    float *cost = malloc(sizeof(float) * ((size_t)n + 1));
    int *from = malloc(sizeof(int) * ((size_t)n + 1));
    cost[0] = 0.0f;
    for(int b = 1; b <= n; b++) {
        cost[b] = 1e30f;
        from[b] = b - 1;
        int seen = 0; // directions in the run: one that turns back is not a line
        for(int a = b - 1; a >= 0 && b - a <= MAX_RUN; a--) {
            const float dx = p[a + 1].x - p[a].x, dy = p[a + 1].y - p[a].y;
            seen |= dx > 0.5f ? 1 : (dx < -0.5f ? 2 : (dy > 0.5f ? 4 : 8));
            if((seen & 3) == 3 || (seen & 12) == 12) {
                break;
            }
            line l;
            const float rest = b - a > 1 ? fit_line(s, a, b, &l) : 0.0f;
            const float total = cost[a] + LINE_COST + BEND_COST * rest;
            if(total >= cost[b]) {
                continue;
            }
            bool close = true;
            for(int i = a; i < b && close && b - a > 2; i++) {
                close = distance(project(&l, mid[i]), mid[i]) <= DEVIATION;
            }
            if(close) {
                cost[b] = total;
                from[b] = a;
            }
        }
    }
    // The lines, last one first
    int count = 0;
    for(int b = n; b > 0; b = from[b]) {
        count++;
    }
    line *lines = malloc(sizeof(line) * (size_t)count);
    int *start = malloc(sizeof(int) * ((size_t)count + 1));
    start[count] = n;
    for(int b = n, k = count - 1; b > 0; b = from[b], k--) {
        start[k] = from[b];
        if(b - from[b] > 1) {
            fit_line(s, from[b], b, &lines[k]);
        } else {
            lines[k].at = mid[b - 1];
            lines[k].dir.x = p[b].x - p[b - 1].x;
            lines[k].dir.y = p[b].y - p[b - 1].y;
        }
    }
    for(int k = 0; k < count; k++) {
        for(int i = start[k] + 1; i < start[k + 1]; i++) {
            out[i] = project(&lines[k], p[i]);
        }
        if(k > 0) {
            out[start[k]] = corner(&lines[k - 1], &lines[k], p[start[k]]);
        }
    }
    if(closed && count > 1) {
        out[0] = corner(&lines[count - 1], &lines[0], p[0]);
    } else {
        out[0] = closed ? p[0] : project(&lines[0], p[0]);
    }
    out[n] = closed ? out[0] : project(&lines[count - 1], p[n]);
    free(start);
    free(lines);
    free(from);
    free(cost);
    free(mid);
    free(s);
}

// The point of a closed chain where it turns most: a corner, where a line may start
static int sharpest(const point *p, int n) {
    const int reach = n / 6 < 8 ? (n / 6 < 1 ? 1 : n / 6) : 8;
    int best = 0;
    float lowest = 1e30f;
    for(int i = 0; i < n; i++) {
        const float d = distance(p[(i + reach) % n], p[(i - reach + n) % n]);
        if(d < lowest) {
            lowest = d;
            best = i;
        }
    }
    return best;
}

static void straighten_chains(grid *g) {
    const size_t points = (size_t)(g->w + 1) * (size_t)(g->h + 1);
    point *p = malloc(sizeof(point) * (points * 2 + 2)), *turned = malloc(sizeof(point) * (points * 2 + 2));
    point *out = malloc(sizeof(point) * (points * 2 + 2));
    for(int y = 0; y <= g->h; y++) {
        for(int x = 0; x <= g->w; x++) {
            for(int d = 0; d < 2; d++) {
                if(g->done[crack_index(g, x, y, d)] || crack_strength(g, x, y, d) <= 0.0f) {
                    continue;
                }
                // Back to the start of the chain, or once around it
                int cx = x, cy = y, dir = d;
                bool closed = false;
                int back;
                while((back = g->through[point_index(g, cx, cy) * 4 + (size_t)dir]) >= 0) {
                    cx += dir_x[back];
                    cy += dir_y[back];
                    dir = (back + 2) & 3;
                    if(cx == x && cy == y && dir == d) {
                        closed = true;
                        break;
                    }
                }
                int n = 0;
                const int sx = cx, sy = cy, sd = dir;
                for(;;) {
                    p[n].x = (float)cx;
                    p[n].y = (float)cy;
                    n++;
                    g->done[crack_index(g, cx, cy, dir)] = 1;
                    cx += dir_x[dir];
                    cy += dir_y[dir];
                    const int next = g->through[point_index(g, cx, cy) * 4 + (size_t)((dir + 2) & 3)];
                    if(next < 0 || (closed && cx == sx && cy == sy && next == sd)) {
                        break;
                    }
                    dir = next;
                }
                p[n].x = (float)cx;
                p[n].y = (float)cy;
                const point *chain = p;
                if(closed) {
                    const int first = sharpest(p, n);
                    for(int i = 0; i <= n; i++) {
                        turned[i] = p[(first + i) % n];
                    }
                    chain = turned;
                }
                straighten(chain, n, closed, out);
                // A point moves with the line that goes through it, not with lines that end there
                for(int i = 0; i <= n; i++) {
                    const size_t at = point_index(g, (int)chain[i].x, (int)chain[i].y);
                    if(closed || (i > 0 && i < n) || !g->fixed[at]) {
                        const bool ends = !closed && (i == 0 || i == n);
                        bool passes = false;
                        for(int k = 0; k < 4 && ends; k++) {
                            passes = passes || g->through[at * 4 + (size_t)k] >= 0;
                        }
                        if(!passes) {
                            g->pos[at] = out[i];
                            g->fixed[at] = 1;
                        }
                    }
                }
            }
        }
    }
    free(out);
    free(turned);
    free(p);
}

// Points inside a part go along with the boundaries around it, so that cells keep their order
static void settle(grid *g) {
    for(int pass = 0; pass < 12; pass++) {
        for(int y = 1; y < g->h; y++) {
            for(int x = 1; x < g->w; x++) {
                const size_t i = point_index(g, x, y);
                if(g->fixed[i]) {
                    continue;
                }
                const point *l = &g->pos[i - 1], *r = &g->pos[i + 1];
                const point *u = &g->pos[i - (size_t)(g->w + 1)], *d = &g->pos[i + (size_t)(g->w + 1)];
                g->pos[i].x = 0.25f * (l->x + r->x + u->x + d->x);
                g->pos[i].y = 0.25f * (l->y + r->y + u->y + d->y);
            }
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Filling

// Which cell each sample is in, k samples to a cell
static int *fill_cells(const grid *g, int k) {
    const int W = g->w * k, H = g->h * k;
    int *owner = malloc(sizeof(int) * (size_t)W * (size_t)H);
    for(int y = 0; y < H; y++) {
        for(int x = 0; x < W; x++) {
            owner[(size_t)y * W + x] = (y / k) * g->w + x / k;
        }
    }
    for(int y = 0; y < g->h; y++) {
        for(int x = 0; x < g->w; x++) {
            const point q[4] = {g->pos[point_index(g, x, y)], g->pos[point_index(g, x + 1, y)],
                                g->pos[point_index(g, x + 1, y + 1)], g->pos[point_index(g, x, y + 1)]};
            float top = q[0].y, bottom = q[0].y;
            for(int i = 1; i < 4; i++) {
                top = fminf(top, q[i].y);
                bottom = fmaxf(bottom, q[i].y);
            }
            const int y0 = clampi((int)floorf(top * (float)k), 0, H), y1 = clampi((int)ceilf(bottom * (float)k), 0, H);
            for(int sy = y0; sy < y1; sy++) {
                const float at = ((float)sy + 0.5f) / (float)k;
                float cross[4];
                int n = 0;
                for(int i = 0; i < 4; i++) {
                    const point a = q[i], b = q[(i + 1) & 3];
                    if((a.y <= at) != (b.y <= at)) {
                        float c = a.x + (at - a.y) / (b.y - a.y) * (b.x - a.x);
                        int m = n++;
                        for(; m > 0 && cross[m - 1] > c; m--) {
                            cross[m] = cross[m - 1];
                        }
                        cross[m] = c;
                    }
                }
                for(int i = 0; i + 1 < n; i += 2) {
                    const int x0 = clampi((int)ceilf(cross[i] * (float)k - 0.5f), 0, W);
                    const int x1 = clampi((int)ceilf(cross[i + 1] * (float)k - 0.5f), 0, W);
                    for(int sx = x0; sx < x1; sx++) {
                        owner[(size_t)sy * W + sx] = y * g->w + x;
                    }
                }
            }
        }
    }
    return owner;
}

// The colour at a place in a cell: its own, flowing over into neighbours that are nearly the same
static void shade(const float *img, int w, int h, float x, float y, const float *own, float soft, float *out) {
    const int cx = (int)floorf(x), cy = (int)floorf(y);
    float total = 0.2f;
    for(int c = 0; c < CH; c++) {
        out[c] = total * own[c];
    }
    for(int j = clampi(cy - 1, 0, h - 1); j <= clampi(cy + 1, 0, h - 1); j++) {
        for(int i = clampi(cx - 1, 0, w - 1); i <= clampi(cx + 1, 0, w - 1); i++) {
            const float dx = fabsf((float)i + 0.5f - x) / 1.5f, dy = fabsf((float)j + 0.5f - y) / 1.5f;
            if(dx >= 1.0f || dy >= 1.0f) {
                continue;
            }
            const float *p = &img[((size_t)j * w + i) * CH];
            const float alike = 1.0f - difference(own, p) / soft;
            if(alike <= 0.0f) {
                continue;
            }
            const float f = (1.0f - dx * dx) * (1.0f - dy * dy) * fminf(1.0f, 2.0f * alike);
            for(int c = 0; c < CH; c++) {
                out[c] += f * p[c];
            }
            total += f;
        }
    }
    for(int c = 0; c < CH; c++) {
        out[c] /= total;
    }
}

float *remaster_facets(const float *src, int w, int h, int scale, float soft) {
    const int bw = w + 2 * BORDER, bh = h + 2 * BORDER;
    float *img = calloc((size_t)bw * (size_t)bh * CH, sizeof(float));
    for(int y = 0; y < h; y++) {
        memcpy(&img[((size_t)(y + BORDER) * bw + BORDER) * CH], &src[(size_t)y * w * CH],
               sizeof(float) * (size_t)w * CH);
    }
    float *clean = malloc(sizeof(float) * (size_t)bw * (size_t)bh * CH);
    memcpy(clean, img, sizeof(float) * (size_t)bw * (size_t)bh * CH);
    uint8_t *halves = calloc((size_t)bw * (size_t)bh, 1);
    float *before = malloc(sizeof(float) * (size_t)bw * (size_t)bh * CH);
    for(int pass = 0; pass < 2; pass++) { // what is left of a short run in the first pass is loose in the second
        memcpy(before, clean, sizeof(float) * (size_t)bw * (size_t)bh * CH);
        split_soft_edges(before, bw, bh, clean, halves);
    }
    free(before);
    float *cells = make_cells(clean, bw, bh);
    fill_halves(clean, halves, bw, bh, cells);
    free(halves);
    grid g;
    g.w = bw * CELLS;
    g.h = bh * CELLS;
    g.px = cells;
    const size_t points = (size_t)(g.w + 1) * (size_t)(g.h + 1);
    g.strength = calloc(points * 2, sizeof(float));
    g.through = malloc(points * 4);
    g.done = calloc(points * 2, 1);
    g.fixed = calloc(points, 1);
    g.pos = malloc(sizeof(point) * points);
    for(int y = 0; y <= g.h; y++) {
        for(int x = 0; x <= g.w; x++) {
            g.pos[point_index(&g, x, y)].x = (float)x;
            g.pos[point_index(&g, x, y)].y = (float)y;
        }
    }
    find_boundaries(&g);
    straighten_chains(&g);
    settle(&g);

    const int k = scale * SUPERSAMPLE / CELLS; // samples per cell
    const int W = g.w * k;
    int *owner = fill_cells(&g, k);
    float *out = calloc((size_t)(w * scale) * (size_t)(h * scale) * CH, sizeof(float));
    const float part = 1.0f / (float)(SUPERSAMPLE * SUPERSAMPLE), to_px = 1.0f / (float)(scale * SUPERSAMPLE);
    const int edge = BORDER * scale * SUPERSAMPLE;
    for(int y = 0; y < h * scale * SUPERSAMPLE; y++) {
        for(int x = 0; x < w * scale * SUPERSAMPLE; x++) {
            const float *own = &cells[(size_t)owner[(size_t)(y + edge) * W + x + edge] * CH];
            if(own[0] <= 0.0f) {
                continue;
            }
            float v[CH];
            shade(clean, bw, bh, ((float)(x + edge) + 0.5f) * to_px, ((float)(y + edge) + 0.5f) * to_px, own, soft, v);
            float *o = &out[((size_t)(y / SUPERSAMPLE) * (w * scale) + x / SUPERSAMPLE) * CH];
            for(int c = 0; c < CH; c++) {
                o[c] += part * v[c];
            }
        }
    }
    free(owner);
    free(g.pos);
    free(g.fixed);
    free(g.done);
    free(g.through);
    free(g.strength);
    free(cells);
    free(clean);
    free(img);
    return out;
}
