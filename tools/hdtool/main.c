/*
 * hdtool: frame inventory, artist export and kits, placeholder HD pack, pack validation and packing.
 *
 *   hdtool inventory   <resource dir> <out.tsv>
 *   hdtool export      <resource dir> <out dir>
 *   hdtool placeholder <resource dir> <pack dir> [scale] [--normals] [--parallax] [--hud]
 *   hdtool remaster    <resource dir> <pack dir> <scale> <file...>   (automatic HD art, remaster.h)
 *   hdtool kit         <resource dir> <file> <out dir> [scale]   (art kit for one file, e.g. FIGHTR0; scale 1-8)
 *   hdtool mock        <resource dir> <file> <pack dir> [scale] [--images N] [--defect D]   (pretend delivery, tests)
 *   hdtool validate    <resource dir> <pack dir> [report.txt] [--asset <file>]   (file: e.g. FIGHTR0 or ARENA0)
 *   hdtool check-keys  <resource dir>
 *   hdtool pack        <resource dir> <pack dir> <out dir> [--partial] [--update] [file...]
 *                      (file: e.g. FIGHTR0 or ARENA0.BK; none: all. --partial: frames without art are left out, the
 *                      game draws the original for them. --update: only the files named are packed again, the rest of
 *                      out dir stays.)
 *
 * The HD pack format is described in docs/hd-remaster/13-phase3-results.md; parallax layers of scene backgrounds
 * (parallax/<SCENE>/layers.tsv and its images, compiled to PLX-<SCENE>.ktx2 and parallax.tsv) in
 * docs/hd-remaster/20-phase9-results.md; the HUD theme (hud.tsv, copied into the compiled pack) in
 * docs/hd-remaster/21-phase10-results.md.
 */
#include "formats/af.h"
#include "formats/bk.h"
#include "formats/error.h"
#include "inventory.h"
#include "remaster.h"
#include "resources/af.h"
#include "resources/bk_info.h"
#include "resources/frame_key.h"
#include "resources/hd_art_check.h"
#include "resources/modmanager.h"
#include "utils/allocator.h"
#include "utils/c_string_util.h"
#include "utils/compat.h"
#include "utils/list.h"
#include "utils/path.h"
#include "utils/png_writer.h"
#include "utils/scale2x.h"
#include "utils/str.h"
#include "video/hd_pack.h"
#include <SDL.h>
#include <confuse.h>
#include <math.h>
#include <png.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SILHOUETTE_LIMIT 0.15 // share of the original's opaque pixels that may differ before a warning
#define NORMALS_LIMIT 0.02    // share of covered texels whose normal may be broken before an error

// ---------------------------------------------------------------------------------------------------------------
// Files

static void make_dirs(const char *dir) {
    char buf[1024];
    path_printf(buf, sizeof(buf), "%s", dir);
    for(char *c = buf + 1; *c; c++) {
        if(*c == '/' || *c == '\\') {
            char keep = *c;
            *c = '\0';
            path p;
            path_from_c(&p, buf);
            if(!path_is_directory(&p)) {
                path_mkdir(&p);
            }
            *c = keep;
        }
    }
    path p;
    path_from_c(&p, buf);
    if(!path_is_directory(&p)) {
        path_mkdir(&p);
    }
}

static void make_parent_dirs(const char *file) {
    char buf[1024];
    path_printf(buf, sizeof(buf), "%s", file);
    char *slash = strrchr(buf, '/');
    if(slash != NULL) {
        *slash = '\0';
        make_dirs(buf);
    }
}

static bool file_exists(const char *file) {
    path p;
    path_from_c(&p, file);
    return path_is_file(&p);
}

static bool write_rgba(const char *file, int w, int h, const uint8_t *rgba) {
    make_parent_dirs(file);
    path p;
    path_from_c(&p, file);
    return write_rgb_png(&p, w, h, rgba, true, false);
}

static bool write_indexed(const char *file, int w, int h, const vga_palette *pal, const uint8_t *pixels) {
    make_parent_dirs(file);
    path p;
    path_from_c(&p, file);
    return write_paletted_png(&p, w, h, pal, pixels);
}

static uint8_t *read_rgba(const char *file, int *w, int *h) {
    png_image image;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if(!png_image_begin_read_from_file(&image, file)) {
        return NULL;
    }
    image.format = PNG_FORMAT_RGBA;
    uint8_t *pixels = malloc(PNG_IMAGE_SIZE(image));
    if(pixels == NULL || !png_image_finish_read(&image, NULL, pixels, 0, NULL)) {
        png_image_free(&image);
        free(pixels);
        return NULL;
    }
    *w = (int)image.width;
    *h = (int)image.height;
    return pixels;
}

// ---------------------------------------------------------------------------------------------------------------
// Colours

// The image of this frame needs a colormask: some frame that shows it is drawn with pilot colours
static bool image_has_colormask(const hd_inventory *inv, const hd_frame *f) {
    return inv->frames[f->first].colormask;
}

// Preview colour: the palette as the game shows it in the first fight / the scene.
static void preview_color(const hd_frame *f, uint8_t index, uint8_t *out) {
    if(index == 0) {
        out[0] = out[1] = out[2] = out[3] = 0;
        return;
    }
    out[0] = f->palette->colors[index].r;
    out[1] = f->palette->colors[index].g;
    out[2] = f->palette->colors[index].b;
    out[3] = 255;
}

// HD albedo: player colour regions become neutral grey shading, the colormask says which pilot colour tints them.
// The grey is the shade within the pilot's 16-colour ramp: shade * 17, so 0 (darkest) to 255 (brightest).
static void albedo_color(const hd_frame *f, bool colormask, uint8_t index, uint8_t *out) {
    if(colormask && index != 0 && index < HD_PLAYER_COLOR_INDICES) {
        uint8_t v = (uint8_t)((index % 16) * 17);
        out[0] = out[1] = out[2] = v;
        out[3] = 255;
        return;
    }
    preview_color(f, index, out);
}

static void mask_color(uint8_t index, uint8_t *out) {
    out[0] = out[1] = out[2] = 0;
    out[3] = index != 0 ? 255 : 0;
    if(index != 0 && index < HD_PLAYER_COLOR_INDICES) {
        out[index / 16] = 255; // R primary, G secondary, B tertiary
    }
}

// ---------------------------------------------------------------------------------------------------------------
// inventory

static int cmd_inventory(const hd_inventory *inv, const char *out_file) {
    make_parent_dirs(out_file);
    FILE *out = fopen(out_file, "wb");
    if(out == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", out_file);
        return 2;
    }
    fprintf(out, "# path\tfingerprint\twidth\theight\torigin_x\torigin_y\tpalette_ranges\tpilot_colors\t"
                 "same_image_as\n");
    for(int i = 0; i < inv->count; i++) {
        const hd_frame *f = &inv->frames[i];
        fprintf(out, "%s\t%s\t%d\t%d\t%d\t%d\t%04x\t%d\t%s\n", f->path, f->fingerprint_hex, f->w, f->h, f->pos_x,
                f->pos_y, (unsigned)f->ranges, f->player_colors ? 1 : 0, f->first != i ? inv->frames[f->first].path : "-");
    }
    fprintf(out, "# %d frames, %d distinct images, %d used both with pilot colours and with ordinary colours\n",
            inv->count, inv->images, inv->mixed);
    fclose(out);
    printf("hdtool: %d frames, %d distinct images\n", inv->count, inv->images);
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// export

// One sheet per animation: every frame in its own cell, aligned on the origin, with the previous frame
// shown faintly behind it (onion skin) and the origin marked in red.
#define SHEET_MARGIN 4

static bool write_sheet(const hd_inventory *inv, int from, int to, const char *file) {
    int min_x = 0, min_y = 0, max_x = 1, max_y = 1;
    for(int i = from; i < to; i++) {
        const hd_frame *f = &inv->frames[i];
        min_x = f->pos_x < min_x ? f->pos_x : min_x;
        min_y = f->pos_y < min_y ? f->pos_y : min_y;
        max_x = f->pos_x + f->w > max_x ? f->pos_x + f->w : max_x;
        max_y = f->pos_y + f->h > max_y ? f->pos_y + f->h : max_y;
    }
    // A margin of SHEET_MARGIN on every side keeps the origin cross (3 pixels each way) inside the cell
    const int cell_w = max_x - min_x + 2 * SHEET_MARGIN;
    const int cell_h = max_y - min_y + 2 * SHEET_MARGIN;
    const int n = to - from;
    const int cols = n < 8 ? n : 8;
    const int rows = (n + cols - 1) / cols;
    const int sw = cols * cell_w;
    const int sh = rows * cell_h;
    uint8_t *rgba = calloc((size_t)sw * (size_t)sh, 4);
    if(rgba == NULL) {
        return false;
    }
    for(int k = 0; k < n; k++) {
        const int cx = (k % cols) * cell_w + SHEET_MARGIN - min_x; // where the origin is
        const int cy = (k / cols) * cell_h + SHEET_MARGIN - min_y;
        for(int layer = 0; layer < 2; layer++) {
            if(layer == 0 && k == 0) {
                continue;
            }
            const hd_frame *f = &inv->frames[from + k - (layer == 0 ? 1 : 0)];
            for(int y = 0; y < f->h; y++) {
                for(int x = 0; x < f->w; x++) {
                    uint8_t index = f->pixels[y * f->w + x];
                    if(index == 0) {
                        continue;
                    }
                    uint8_t *px = &rgba[(((size_t)(cy + f->pos_y + y)) * (size_t)sw + (size_t)(cx + f->pos_x + x)) * 4];
                    if(layer == 0) {
                        px[0] = px[1] = px[2] = 128;
                        px[3] = 70;
                    } else {
                        preview_color(f, index, px);
                    }
                }
            }
        }
        for(int d = -3; d <= 3; d++) {
            uint8_t *h1 = &rgba[((size_t)cy * (size_t)sw + (size_t)(cx + d)) * 4];
            uint8_t *v1 = &rgba[((size_t)(cy + d) * (size_t)sw + (size_t)cx) * 4];
            h1[0] = v1[0] = 255;
            h1[1] = v1[1] = h1[2] = v1[2] = 0;
            h1[3] = v1[3] = 255;
        }
    }
    bool ok = write_rgba(file, sw, sh, rgba);
    free(rgba);
    return ok;
}

static void json_ranges(FILE *out, uint16_t ranges) {
    fprintf(out, "[");
    bool first = true;
    for(int r = 0; r < 16; r++) {
        if(ranges & (1u << r)) {
            fprintf(out, "%s%d", first ? "" : ", ", r);
            first = false;
        }
    }
    fprintf(out, "]");
}

static int cmd_export(const hd_inventory *inv, const char *out_dir) {
    char file[1024];
    uint8_t *rgba = NULL;
    size_t rgba_size = 0;
    for(int i = 0; i < inv->count; i++) {
        const hd_frame *f = &inv->frames[i];
        size_t need = (size_t)f->w * (size_t)f->h * 4;
        if(need > rgba_size) {
            rgba = realloc(rgba, need);
            rgba_size = need;
        }
        for(int p = 0; p < f->w * f->h; p++) {
            preview_color(f, f->pixels[p], &rgba[(size_t)p * 4]);
        }
        path_printf(file, sizeof(file), "%s/frames/%s.png", out_dir, f->path);
        bool ok = write_rgba(file, f->w, f->h, rgba);
        path_printf(file, sizeof(file), "%s/frames/%s.indexed.png", out_dir, f->path);
        ok = ok && write_indexed(file, f->w, f->h, f->palette, f->pixels);
        if(!ok) {
            fprintf(stderr, "hdtool: cannot write %s\n", file);
            free(rgba);
            return 2;
        }
    }
    free(rgba);

    // Onion-skin sheets, one per animation
    int sheets = 0;
    for(int i = 0; i < inv->count;) {
        int j = i;
        while(j < inv->count && inv->frames[j].key.source == inv->frames[i].key.source &&
              inv->frames[j].key.anim == inv->frames[i].key.anim &&
              strcmp(inv->frames[j].key.file, inv->frames[i].key.file) == 0) {
            j++;
        }
        path_printf(file, sizeof(file), "%s/sheets/%s/%s%u.png", out_dir, inv->frames[i].key.file,
                    inv->frames[i].key.source == FRAME_SOURCE_AF ? "move" : "anim", (unsigned)inv->frames[i].key.anim);
        if(!write_sheet(inv, i, j, file)) {
            fprintf(stderr, "hdtool: cannot write %s\n", file);
            return 2;
        }
        sheets++;
        i = j;
    }

    // Manifest
    path_printf(file, sizeof(file), "%s/manifest.json", out_dir);
    FILE *out = fopen(file, "wb");
    if(out == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
        return 2;
    }
    fprintf(out, "{\n  \"format\": 1,\n  \"fingerprint\": \"fnv1a64(width, height, transparent index, pixels)\",\n");
    fprintf(out, "  \"player_color_indices\": [0, %d],\n  \"frames\": [\n", HD_PLAYER_COLOR_INDICES - 1);
    for(int i = 0; i < inv->count; i++) {
        const hd_frame *f = &inv->frames[i];
        fprintf(out,
                "    {\"path\": \"%s\", \"fingerprint\": \"%s\", \"width\": %d, \"height\": %d, \"origin\": [%d, %d], "
                "\"palette_ranges\": ",
                f->path, f->fingerprint_hex, f->w, f->h, f->pos_x, f->pos_y);
        json_ranges(out, f->ranges);
        fprintf(out, ", \"pilot_colors\": %s, \"colormask\": %s", f->player_colors ? "true" : "false",
                image_has_colormask(inv, f) ? "true" : "false");
        if(f->first != i) {
            fprintf(out, ", \"same_image_as\": \"%s\"", inv->frames[f->first].path);
        }
        fprintf(out, "}%s\n", i + 1 < inv->count ? "," : "");
    }
    fprintf(out, "  ],\n  \"images\": [\n");
    int written = 0;
    for(int i = 0; i < inv->count; i++) {
        if(inv->frames[i].first != i) {
            continue;
        }
        fprintf(out, "    {\"fingerprint\": \"%s\", \"paths\": [", inv->frames[i].fingerprint_hex);
        bool first = true;
        for(int k = i; k < inv->count; k++) {
            if(inv->frames[k].first == i) {
                fprintf(out, "%s\"%s\"", first ? "" : ", ", inv->frames[k].path);
                first = false;
            }
        }
        written++;
        fprintf(out, "]}%s\n", written < inv->images ? "," : "");
    }
    fprintf(out, "  ]\n}\n");
    fclose(out);
    printf("hdtool: exported %d frames (%d distinct images) and %d sheets to %s\n", inv->count, inv->images, sheets,
           out_dir);
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// placeholder

// Where a pack keeps the art of a frame: images used by several frames are stored once, by fingerprint.
static void art_base(const hd_frame *f, const hd_frame *first, char *out, size_t size, const char *pack_dir) {
    if(first->uses > 1) {
        path_printf(out, size, "%s/by-fingerprint/%s", pack_dir, f->fingerprint_hex);
    } else {
        path_printf(out, size, "%s/%s", pack_dir, f->path);
    }
}

// Box blur of a w x h float image with radius r, in place (tmp: w * h floats).
static void box_blur(float *img, float *tmp, int w, int h, int r) {
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++) {
            float sum = 0.0f;
            for(int k = -r; k <= r; k++) {
                const int xx = x + k < 0 ? 0 : (x + k >= w ? w - 1 : x + k);
                sum += img[y * w + xx];
            }
            tmp[y * w + x] = sum / (float)(2 * r + 1);
        }
    }
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++) {
            float sum = 0.0f;
            for(int k = -r; k <= r; k++) {
                const int yy = y + k < 0 ? 0 : (y + k >= h ? h - 1 : y + k);
                sum += tmp[yy * w + x];
            }
            img[y * w + x] = sum / (float)(2 * r + 1);
        }
    }
}

// Normal map from the shape of the art: its outline rounded off like a pillow, with a little relief from its
// brightness. RGB = normal (0.5 = 0; green points up), alpha = the art's alpha.
static void placeholder_normals(const uint8_t *art, int w, int h, int scale, uint8_t *out) {
    float *height = malloc(sizeof(float) * (size_t)w * (size_t)h);
    float *tmp = malloc(sizeof(float) * (size_t)w * (size_t)h);
    for(int p = 0; p < w * h; p++) {
        height[p] = art[p * 4 + 3] / 255.0f;
    }
    box_blur(height, tmp, w, h, 2 * scale);
    box_blur(height, tmp, w, h, 2 * scale);
    const float relief = 0.12f;
    const float depth = 3.0f * (float)scale; // how high the pillow is, in art pixels
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++) {
            const int p = y * w + x;
            const int xl = x > 0 ? p - 1 : p, xr = x < w - 1 ? p + 1 : p;
            const int yu = y > 0 ? p - w : p, yd = y < h - 1 ? p + w : p;
            float hx = (height[xr] - height[xl]) * depth;
            float hy = (height[yd] - height[yu]) * depth;
            const uint8_t *right = &art[xr * 4], *left = &art[xl * 4], *below = &art[yd * 4], *above = &art[yu * 4];
            hx += relief * (float)((right[0] + right[1] + right[2]) - (left[0] + left[1] + left[2])) / 765.0f *
                  (float)scale;
            hy += relief * (float)((below[0] + below[1] + below[2]) - (above[0] + above[1] + above[2])) / 765.0f *
                  (float)scale;
            // Surface z = height: normal (-dz/dx, -dz/dy_up, 1), image rows count down
            float nx = -hx, ny = hy, nz = 1.0f;
            const float len = sqrtf(nx * nx + ny * ny + nz * nz);
            nx /= len;
            ny /= len;
            nz /= len;
            out[p * 4 + 0] = (uint8_t)(nx * 127.5f + 128.0f > 255.0f ? 255 : nx * 127.5f + 128.0f);
            out[p * 4 + 1] = (uint8_t)(ny * 127.5f + 128.0f > 255.0f ? 255 : ny * 127.5f + 128.0f);
            out[p * 4 + 2] = (uint8_t)(nz * 127.5f + 128.0f > 255.0f ? 255 : nz * 127.5f + 128.0f);
            out[p * 4 + 3] = art[p * 4 + 3];
        }
    }
    free(tmp);
    free(height);
}

// ---------------------------------------------------------------------------------------------------------------
// Parallax layers of scene backgrounds: parallax/<SCENE>/layers.tsv lists the layers back to front, one per line:
// image file (in that folder) and depth in thousandths (1000 = the playfield). Every layer covers the whole
// background at the pack's scale; its transparent parts show the layers behind it.

#define PARALLAX_MAX_LAYERS 8 // as HD_PACK_MAX_PARALLAX_LAYERS
#define PARALLAX_DEPTH_MIN 100

typedef struct parallax_set {
    char scene[16];
    int count;
    char image[PARALLAX_MAX_LAYERS][64];
    int depth[PARALLAX_MAX_LAYERS];
} parallax_set;

// The background of a scene file (e.g. ARENA0) and its first palette. *pixels: free with free().
static bool load_background(const char *resource_dir, const char *scene, int *w, int *h, uint8_t **pixels,
                            vga_palette *pal) {
    char file[1024];
    path_printf(file, sizeof(file), "%s/%s.BK", resource_dir, scene);
    path p;
    path_from_c(&p, file);
    sd_bk_file bk;
    sd_bk_create(&bk);
    bool ok = sd_bk_load(&bk, &p) == SD_SUCCESS;
    const sd_vga_image *img = ok ? sd_bk_get_background(&bk) : NULL;
    ok = img != NULL && img->w > 0 && img->h > 0;
    if(ok) {
        *w = (int)img->w;
        *h = (int)img->h;
        *pixels = malloc((size_t)img->w * img->h);
        memcpy(*pixels, img->data, (size_t)img->w * img->h);
        memset(pal, 0, sizeof(*pal));
        if(bk.palette_count > 0) {
            *pal = *sd_bk_get_palette(&bk, 0);
        }
    } else {
        fprintf(stderr, "hdtool: %s has no background\n", file);
    }
    sd_bk_free(&bk);
    return ok;
}

// Read parallax/<scene>/layers.tsv. false (and a message) if it is malformed.
static bool read_parallax_set(const char *pack_dir, const char *scene, parallax_set *set) {
    char file[1024];
    path_printf(file, sizeof(file), "%s/parallax/%s/layers.tsv", pack_dir, scene);
    FILE *in = fopen(file, "rb");
    if(in == NULL) {
        fprintf(stderr, "hdtool: cannot read %s\n", file);
        return false;
    }
    memset(set, 0, sizeof(*set));
    path_printf(set->scene, sizeof(set->scene), "%s", scene);
    char line[256];
    bool ok = true;
    while(ok && fgets(line, sizeof(line), in) != NULL) {
        line[strcspn(line, "\r\n")] = 0;
        if(line[0] == 0 || line[0] == '#') {
            continue;
        }
        char *tab = strchr(line, '\t');
        ok = tab != NULL && set->count < PARALLAX_MAX_LAYERS && tab - line < 64 && tab != line &&
             strchr(line, '/') == NULL && strchr(line, '\\') == NULL;
        if(ok) {
            *tab = 0;
            const int depth = atoi(tab + 1);
            ok = depth >= PARALLAX_DEPTH_MIN && depth <= 1000;
            path_printf(set->image[set->count], sizeof(set->image[0]), "%s", line);
            set->depth[set->count++] = depth;
        }
    }
    fclose(in);
    if(!ok || set->count == 0) {
        fprintf(stderr, "hdtool: %s is malformed (lines: image, tab, depth %d..1000; at most %d)\n", file,
                PARALLAX_DEPTH_MIN, PARALLAX_MAX_LAYERS);
        return false;
    }
    return true;
}

static int compare_scene_names(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

// The scenes with a parallax folder, sorted. Returns their number (at most max).
static int list_parallax_scenes(const char *pack_dir, char (*names)[16], int max) {
    char dir[1024];
    path_printf(dir, sizeof(dir), "%s/parallax", pack_dir);
    path p;
    path_from_c(&p, dir);
    if(!path_is_directory(&p)) {
        return 0;
    }
    list entries;
    list_create(&entries);
    path_glob(&p, &entries, "*");
    int n = 0;
    iterator it;
    path *entry;
    list_iter_begin(&entries, &it);
    foreach(it, entry) {
        str fn;
        path_filename(entry, &fn);
        if(path_is_directory(entry) && str_c(&fn)[0] != '.' && strlen(str_c(&fn)) < 16 && n < max) {
            path_printf(names[n++], 16, "%s", str_c(&fn));
        }
        str_free(&fn);
    }
    list_free(&entries);
    qsort(names, (size_t)n, sizeof(names[0]), compare_scene_names);
    return n;
}

// The HD HUD's theme (hud.tsv): one line per colour role, see hd_pack_parse_hud_theme(). The placeholder's is meant
// to be seen: green health, amber endurance, light frames.
static const char *placeholder_hud_theme =
    "# HUD theme of the placeholder pack (hdtool placeholder --hud): role, top, middle and bottom colour (RRGGBB or\n"
    "# RRGGBBAA), or the letters' outline in thousandths of a font pixel\n"
    "frame\tF0F0F0\tA0A0A0\t404040\n"
    "back\t102018E0\n"
    "back_flash\t603010E0\n"
    "health\tB0FF60\t40C040\t107020\n"
    "endurance\tFFE070\tE0A020\t805010\n"
    "trail\tFFFFFFC0\n"
    "text\tFFFFFF\n"
    "text_shadow\t102030\n"
    "outline\t500\n";

static int placeholder_hud(const char *pack_dir) {
    char file[1024];
    path_printf(file, sizeof(file), "%s/hud.tsv", pack_dir);
    FILE *out = fopen(file, "wb");
    if(out == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
        return 2;
    }
    fputs(placeholder_hud_theme, out);
    fclose(out);
    printf("hdtool: wrote a HUD theme to %s\n", file);
    return 0;
}

// Read a pack's hud.tsv. Returns 0 if there is none, 1 if it is valid (text set; free it), -1 if it is malformed.
static int read_hud_theme(const char *pack_dir, char **text) {
    char file[1024];
    path_printf(file, sizeof(file), "%s/hud.tsv", pack_dir);
    *text = NULL;
    FILE *in = fopen(file, "rb");
    if(in == NULL) {
        return 0;
    }
    fseek(in, 0, SEEK_END);
    const long len = ftell(in);
    fseek(in, 0, SEEK_SET);
    if(len < 0 || len > 65536) {
        fclose(in);
        return -1;
    }
    char *buf = calloc((size_t)len + 1, 1);
    const size_t got = fread(buf, 1, (size_t)len, in);
    fclose(in);
    hd_pack_hud_theme theme;
    if(got != (size_t)len || !hd_pack_parse_hud_theme(&theme, buf)) {
        free(buf);
        return -1;
    }
    *text = buf;
    return 1;
}

// Placeholder layers of the arenas: the background scaled up, cut into a far layer (all of it), a middle one (from
// row 90 down) and the floor (from row 150 down, at the depth of the playfield), with soft edges.
static int placeholder_parallax(const char *resource_dir, const char *pack_dir, int scale) {
    static const int cut_row[3] = {0, 90, 150};
    static const int depth[3] = {400, 700, 1000};
    int sets = 0;
    for(int a = 0; a < 5; a++) {
        char scene[16];
        path_printf(scene, sizeof(scene), "ARENA%d", a);
        int w, h;
        uint8_t *pixels;
        vga_palette pal;
        if(!load_background(resource_dir, scene, &w, &h, &pixels, &pal)) {
            return 2;
        }
        for(int s = 1; s < scale; s *= 2) {
            uint8_t *next = malloc((size_t)w * (size_t)h * 4);
            scale2x(pixels, w, h, next);
            free(pixels);
            pixels = next;
            w *= 2;
            h *= 2;
        }
        char file[1024];
        path_printf(file, sizeof(file), "%s/parallax/%s/layers.tsv", pack_dir, scene);
        make_parent_dirs(file);
        FILE *tsv = fopen(file, "wb");
        bool ok = tsv != NULL;
        if(ok) {
            fprintf(tsv, "# image\tdepth (1000 = playfield), back to front\n");
        }
        uint8_t *rgba = malloc((size_t)w * (size_t)h * 4);
        for(int k = 0; k < 3 && ok; k++) {
            const float edge = 8.0f * (float)scale;
            for(int y = 0; y < h; y++) {
                const float t = ((float)y - (float)(cut_row[k] * scale)) / edge;
                const uint8_t alpha = k == 0 ? 255 : (uint8_t)(t <= 0.0f ? 0 : t >= 1.0f ? 255 : t * 255.0f + 0.5f);
                for(int x = 0; x < w; x++) {
                    const vga_color *col = &pal.colors[pixels[(size_t)y * w + x]];
                    uint8_t *o = &rgba[((size_t)y * w + x) * 4];
                    o[0] = col->r;
                    o[1] = col->g;
                    o[2] = col->b;
                    o[3] = alpha;
                }
            }
            path_printf(file, sizeof(file), "%s/parallax/%s/layer%d.png", pack_dir, scene, k);
            ok = write_rgba(file, w, h, rgba);
            if(ok) {
                fprintf(tsv, "layer%d.png\t%d\n", k, depth[k]);
            }
        }
        free(rgba);
        free(pixels);
        if(tsv != NULL) {
            fclose(tsv);
        }
        if(!ok) {
            fprintf(stderr, "hdtool: cannot write %s\n", file);
            return 2;
        }
        sets++;
    }
    printf("hdtool: wrote placeholder parallax layers for %d arenas to %s/parallax\n", sets, pack_dir);
    return 0;
}

static int cmd_placeholder(const hd_inventory *inv, const char *pack_dir, int scale, bool normals) {
    make_dirs(pack_dir);
    char file[1024];
    path_printf(file, sizeof(file), "%s/pack.ini", pack_dir);
    FILE *ini = fopen(file, "wb");
    if(ini == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
        return 2;
    }
    fprintf(ini, "name = \"placeholder\"\nversion = \"1.0.0\"\nscale = %d\n", scale);
    fclose(ini);

    int written = 0;
    for(int i = 0; i < inv->count; i++) {
        const hd_frame *f = &inv->frames[i];
        if(f->first != i) {
            continue; // same image as an earlier frame
        }
        // Scale2x until the scale is reached
        int w = f->w, h = f->h;
        uint8_t *cur = malloc((size_t)w * (size_t)h);
        memcpy(cur, f->pixels, (size_t)w * (size_t)h);
        for(int s = 1; s < scale; s *= 2) {
            uint8_t *next = malloc((size_t)w * (size_t)h * 4);
            scale2x(cur, w, h, next);
            free(cur);
            cur = next;
            w *= 2;
            h *= 2;
        }
        uint8_t *rgba = malloc((size_t)w * (size_t)h * 4);
        for(int p = 0; p < w * h; p++) {
            albedo_color(f, image_has_colormask(inv, f), cur[p], &rgba[(size_t)p * 4]);
        }
        char base[1024];
        art_base(f, f, base, sizeof(base), pack_dir);
        path_printf(file, sizeof(file), "%s.png", base);
        bool ok = write_rgba(file, w, h, rgba);
        if(ok && normals) {
            uint8_t *n = malloc((size_t)w * (size_t)h * 4);
            placeholder_normals(rgba, w, h, scale, n);
            path_printf(file, sizeof(file), "%s.normal.png", base);
            ok = write_rgba(file, w, h, n);
            free(n);
        }
        if(ok && image_has_colormask(inv, f)) {
            for(int p = 0; p < w * h; p++) {
                mask_color(cur[p], &rgba[(size_t)p * 4]);
            }
            path_printf(file, sizeof(file), "%s.mask.png", base);
            ok = write_rgba(file, w, h, rgba);
        }
        free(rgba);
        free(cur);
        if(!ok) {
            fprintf(stderr, "hdtool: cannot write %s\n", file);
            return 2;
        }
        written++;
    }
    printf("hdtool: wrote %d placeholder images at %dx%s for %d frames to %s\n", written, scale,
           normals ? " with normal maps" : "", inv->count, pack_dir);
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// remaster: automatic HD art of whole game files, see remaster.h

static uint8_t to_byte(float v) {
    return (uint8_t)(v <= 0.0f ? 0.0f : (v >= 1.0f ? 255.0f : v * 255.0f + 0.5f));
}

// The colour of the art (channel 1: the colour, 4: the colormask), not multiplied by its coverage
static void remaster_to_rgba(const float *art, size_t pixels, int channel, uint8_t *rgba) {
    for(size_t p = 0; p < pixels; p++) {
        const float *px = &art[p * REMASTER_CHANNELS];
        uint8_t *o = &rgba[p * 4];
        o[3] = to_byte(px[0]);
        for(int c = 0; c < 3; c++) {
            o[c] = o[3] != 0 ? to_byte(px[channel + c] / px[0]) : 0;
        }
    }
}

// The images to make, shared by the threads
typedef struct remaster_jobs {
    const hd_inventory *inv;
    const char *pack_dir;
    int scale;
    bool plates; // a HAR file; by the file asked for, as its images can be in a scene file first
    const hd_frame **frames;
    int count;
    SDL_atomic_t next;
    SDL_atomic_t failed;
    SDL_mutex *files; // one thread writes at a time
} remaster_jobs;

// Art and colormask of one image
static bool remaster_frame(remaster_jobs *jobs, const hd_frame *f) {
    const hd_inventory *inv = jobs->inv;
    const int scale = jobs->scale;
    const size_t small = (size_t)f->w * (size_t)f->h;
    const bool colormask = image_has_colormask(inv, f);
    float *src = calloc(small * REMASTER_CHANNELS, sizeof(float));
    for(size_t p = 0; p < small; p++) {
        uint8_t color[4], mask[4];
        albedo_color(f, colormask, f->pixels[p], color);
        mask_color(f->pixels[p], mask);
        float *o = &src[p * REMASTER_CHANNELS];
        o[0] = color[3] / 255.0f;
        for(int c = 0; c < 3; c++) {
            o[1 + c] = color[3] != 0 ? color[c] / 255.0f : 0.0f;
            o[4 + c] = colormask ? mask[c] / 255.0f : 0.0f;
        }
    }
    // Robots and the big texts are made of flat plates; small images in scenes (lamps, lights) have round shapes
    const bool plates = jobs->plates || f->w >= 32 || f->h >= 32;
    const remaster_options options = remaster_sprite_options();
    float *art =
        plates ? remaster_facets(src, f->w, f->h, scale, 0.16f) : remaster_image(src, f->w, f->h, scale, &options);
    free(src);

    const int w = f->w * scale, h = f->h * scale;
    const size_t bytes = (size_t)w * (size_t)h * 4;
    uint8_t *color = malloc(bytes), *mask = malloc(bytes);
    remaster_to_rgba(art, (size_t)w * (size_t)h, 1, color);
    remaster_to_rgba(art, (size_t)w * (size_t)h, 4, mask);
    free(art);
    char base[1024], file[1100];
    SDL_LockMutex(jobs->files);
    art_base(f, f, base, sizeof(base), jobs->pack_dir);
    path_printf(file, sizeof(file), "%s.png", base);
    bool ok = write_rgba(file, w, h, color);
    if(colormask) {
        path_printf(file, sizeof(file), "%s.mask.png", base);
        ok = ok && write_rgba(file, w, h, mask);
    }
    SDL_UnlockMutex(jobs->files);
    free(mask);
    free(color);
    if(!ok) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
    }
    return ok;
}

static int remaster_thread(void *data) {
    remaster_jobs *jobs = data;
    int i;
    while((i = SDL_AtomicAdd(&jobs->next, 1)) < jobs->count) {
        if(!remaster_frame(jobs, jobs->frames[i])) {
            SDL_AtomicSet(&jobs->failed, 1);
        }
    }
    return 0;
}

// All images, on all processor cores but two
static bool remaster_frames(remaster_jobs *jobs) {
    SDL_Thread *threads[64];
    const int cores = SDL_GetCPUCount() - 2;
    const int count = cores < 1 ? 1 : (cores > 64 ? 64 : cores);
    jobs->files = SDL_CreateMutex();
    for(int i = 0; i < count; i++) {
        threads[i] = SDL_CreateThread(remaster_thread, "remaster", jobs);
    }
    remaster_thread(jobs); // also when no thread could be made
    for(int i = 0; i < count; i++) {
        SDL_WaitThread(threads[i], NULL);
    }
    SDL_DestroyMutex(jobs->files);
    return SDL_AtomicGet(&jobs->failed) == 0;
}

// The background of an arena, as one layer at the depth of the playfield
static bool remaster_background(const char *resource_dir, const char *pack_dir, const char *scene, int scale) {
    int w, h;
    uint8_t *pixels;
    vga_palette pal;
    if(!load_background(resource_dir, scene, &w, &h, &pixels, &pal)) {
        return false;
    }
    float *src = calloc((size_t)w * (size_t)h * REMASTER_CHANNELS, sizeof(float));
    for(size_t p = 0; p < (size_t)w * (size_t)h; p++) {
        const vga_color *col = &pal.colors[pixels[p]];
        float *o = &src[p * REMASTER_CHANNELS];
        o[0] = 1.0f;
        o[1] = col->r / 255.0f;
        o[2] = col->g / 255.0f;
        o[3] = col->b / 255.0f;
    }
    free(pixels);
    const remaster_options options = remaster_background_options();
    float *art = remaster_image(src, w, h, scale, &options);
    free(src);
    const int aw = w * scale, ah = h * scale;
    uint8_t *rgba = malloc((size_t)aw * (size_t)ah * 4);
    remaster_to_rgba(art, (size_t)aw * (size_t)ah, 1, rgba);
    free(art);
    char file[1024];
    path_printf(file, sizeof(file), "%s/parallax/%s/layer0.png", pack_dir, scene);
    bool ok = write_rgba(file, aw, ah, rgba);
    free(rgba);
    path_printf(file, sizeof(file), "%s/parallax/%s/layers.tsv", pack_dir, scene);
    FILE *tsv = ok ? fopen(file, "wb") : NULL;
    if(tsv == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
        return false;
    }
    fprintf(tsv, "# image\tdepth (1000 = playfield), back to front\nlayer0.png\t1000\n");
    fclose(tsv);
    return true;
}

static int cmd_remaster(const hd_inventory *inv, const char *resource_dir, const char *pack_dir, int scale, int nfiles,
                        char **files) {
    make_dirs(pack_dir);
    char file[1024];
    path_printf(file, sizeof(file), "%s/pack.ini", pack_dir);
    FILE *ini = fopen(file, "wb");
    if(ini == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
        return 2;
    }
    fprintf(ini, "name = \"remaster\"\nversion = \"1.0.0\"\nscale = %d\n", scale);
    fclose(ini);
    for(int n = 0; n < nfiles; n++) {
        frame_key key;
        frame_key_set(&key, FRAME_SOURCE_BK, files[n], 0, 0, 0); // upper case, without extension
        int frames = 0;
        remaster_jobs jobs;
        memset(&jobs, 0, sizeof(jobs));
        jobs.inv = inv;
        jobs.pack_dir = pack_dir;
        jobs.scale = scale;
        jobs.frames = calloc((size_t)inv->count, sizeof(*jobs.frames));
        for(int i = 0; i < inv->count; i++) {
            const hd_frame *f = &inv->frames[i];
            if(strcmp(f->key.file, key.file) != 0) {
                continue;
            }
            frames++;
            jobs.plates = f->key.source == FRAME_SOURCE_AF;
            // An image used more often is kept by fingerprint, whichever file it is first in
            bool done = false;
            for(int k = f->first; k < i && !done; k++) {
                done = inv->frames[k].first == f->first && strcmp(inv->frames[k].key.file, key.file) == 0;
            }
            if(!done) {
                jobs.frames[jobs.count++] = &inv->frames[f->first];
            }
        }
        const bool ok = remaster_frames(&jobs);
        free(jobs.frames);
        if(!ok) {
            return 2;
        }
        if(frames == 0) {
            fprintf(stderr, "hdtool: the game has no file %s\n", files[n]);
            return 2;
        }
        if(strncmp(key.file, "ARENA", 5) == 0 && !remaster_background(resource_dir, pack_dir, key.file, scale)) {
            return 2;
        }
        printf("hdtool: %s: %d images at %dx for %d frames\n", key.file, jobs.count, scale, frames);
        fflush(stdout);
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// kit: what an artist needs to draw one game file (a HAR or a scene), docs/hd-remaster/22-phase11-results.md. One
// entry per image to draw (frames that show the same image share it), named as the pack names it.

// Name of a frame's art in a pack, without ".png": by fingerprint for images used more than once
static void art_rel(const hd_inventory *inv, const hd_frame *f, char *out, size_t size) {
    if(inv->frames[f->first].uses > 1) {
        path_printf(out, size, "by-fingerprint/%s", f->fingerprint_hex);
    } else {
        path_printf(out, size, "%s", f->path);
    }
}

// The original, scaled up without smoothing: what to draw over
static uint8_t *kit_reference(const hd_frame *f, int scale, bool mask) {
    const int aw = f->w * scale, ah = f->h * scale;
    uint8_t *rgba = calloc((size_t)aw * (size_t)ah, 4);
    for(int y = 0; y < ah; y++) {
        for(int x = 0; x < aw; x++) {
            const uint8_t index = f->pixels[(y / scale) * f->w + x / scale];
            uint8_t *px = &rgba[((size_t)y * (size_t)aw + (size_t)x) * 4];
            if(mask) {
                mask_color(index, px);
            } else {
                preview_color(f, index, px);
            }
        }
    }
    return rgba;
}

static bool opaque_at(const hd_frame *f, int x, int y) {
    return x >= 0 && y >= 0 && x < f->w && y < f->h && f->pixels[y * f->w + x] != 0;
}

// A layer to put over the drawing: the original's outline (cyan) and, where it is inside the image, the anchor (red
// cross), the point of the image that the game puts at the object's position.
static uint8_t *kit_guide(const hd_frame *f, int scale) {
    const int aw = f->w * scale, ah = f->h * scale;
    uint8_t *rgba = calloc((size_t)aw * (size_t)ah, 4);
    for(int y = 0; y < ah; y++) {
        for(int x = 0; x < aw; x++) {
            const int px = x / scale, py = y / scale;
            if(!opaque_at(f, px, py)) {
                continue;
            }
            const bool edge = (x % scale == 0 && !opaque_at(f, px - 1, py)) ||
                              (x % scale == scale - 1 && !opaque_at(f, px + 1, py)) ||
                              (y % scale == 0 && !opaque_at(f, px, py - 1)) ||
                              (y % scale == scale - 1 && !opaque_at(f, px, py + 1));
            if(edge) {
                uint8_t *p = &rgba[((size_t)y * (size_t)aw + (size_t)x) * 4];
                p[0] = 0;
                p[1] = p[2] = p[3] = 255;
            }
        }
    }
    const int ax = -f->pos_x * scale, ay = -f->pos_y * scale;
    for(int d = -2 * scale; d <= 2 * scale; d++) {
        const int pts[2][2] = {
            {ax + d, ay    },
            {ax,     ay + d}
        };
        for(int k = 0; k < 2; k++) {
            if(pts[k][0] >= 0 && pts[k][1] >= 0 && pts[k][0] < aw && pts[k][1] < ah) {
                uint8_t *p = &rgba[((size_t)pts[k][1] * (size_t)aw + (size_t)pts[k][0]) * 4];
                p[0] = p[3] = 255;
                p[1] = p[2] = 0;
            }
        }
    }
    return rgba;
}

#define KIT_README                                                                                                     \
    "HD art kit for %s, at scale %d (%d art pixels per original pixel)\n"                                              \
    "==================================================================\n"                                             \
    "\n"                                                                                                               \
    "Draw every image listed in images.tsv. Each line: the image's name in the pack, its size, the original's size,\n" \
    "the anchor (in art pixels from the top left; it may lie outside the image), whether it needs a colormask, how\n"  \
    "many frames of the game show it, one of those frames, and a status column for your own bookkeeping.\n"            \
    "\n"                                                                                                               \
    "  reference/<name>.png       the original, scaled up: draw over it\n"                                             \
    "  guide/<name>.png           a layer to lay over your drawing: the original's outline and its anchor\n"           \
    "  mask-template/<name>.mask.png   for images with pilot colours: which parts take the pilot's primary (red),\n"   \
    "                             secondary (green) and tertiary (blue) colour, from the original\n"                   \
    "  sheets/<animation>.png     every animation, frame by frame, with the previous frame faintly behind\n"           \
    "\n"                                                                                                               \
    "Deliver into an HD pack folder (with pack.ini: scale = %d), under the same names:\n"                              \
    "\n"                                                                                                               \
    "  <name>.png           the art: RGBA, straight alpha, sRGB, exactly the size in images.tsv\n"                     \
    "  <name>.mask.png      the colormask, where images.tsv says so: same size; R, G, B = how much of the pilot's\n"   \
    "                       primary, secondary, tertiary colour, alpha = coverage. Draw those parts in grey shades.\n" \
    "  <name>.normal.png    optional: normal map, same size, RGB = normal * 0.5 + 0.5, blue towards the viewer\n"      \
    "  <name>.emissive.png  optional: what glows, same size\n"                                                         \
    "  <name>.ini           optional: bleed_left / bleed_top / bleed_right / bleed_bottom = original pixels the art\n" \
    "                       may go beyond the original image (for glows); the art grows by that much on each side\n"   \
    "\n"                                                                                                               \
    "Keep the silhouette and the anchor: the game hits with the original image, so the art must cover it in the\n"     \
    "same place. Then, in the folder of the game:\n"                                                                   \
    "\n"                                                                                                               \
    "  hdtool validate <resources> <pack folder> report.txt --asset %s\n"                                              \
    "  hdtool pack <resources> <pack folder> <compiled pack> --partial --update %s\n"                                  \
    "  openomf --force-renderer=OpenGL3-HD --hd-pack=<compiled pack> --viewer=%s\n"                                    \
    "\n"                                                                                                               \
    "validate says PASS when every frame has art and nothing is wrong; --partial lets you see unfinished work in "     \
    "the\n"                                                                                                            \
    "game, where the frames without art show the original.\n"

static int cmd_kit(const hd_inventory *inv, const char *file_name, const char *out_dir, int scale) {
    frame_key tmp;
    frame_key_set(&tmp, FRAME_SOURCE_BK, file_name, 0, 0, 0);
    const char *stem = tmp.file;
    char file[1024];
    path_printf(file, sizeof(file), "%s/images.tsv", out_dir);
    make_parent_dirs(file);
    FILE *list = fopen(file, "wb");
    if(list == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
        return 2;
    }
    fprintf(list, "# image\tart width\tart height\toriginal width\toriginal height\tanchor x\tanchor y\tcolormask\t"
                  "frames\tframe\tstatus\n");
    int images = 0, frames = 0, masks = 0, sheets = 0;
    uint64_t *done = malloc(sizeof(uint64_t) * (size_t)inv->count);
    bool ok = true;
    for(int i = 0; i < inv->count && ok; i++) {
        const hd_frame *f = &inv->frames[i];
        if(strcmp(f->key.file, stem) != 0) {
            continue;
        }
        frames++;
        bool seen = false;
        for(int k = 0; k < images && !seen; k++) {
            seen = done[k] == f->key.fingerprint;
        }
        if(seen) {
            continue;
        }
        done[images++] = f->key.fingerprint;
        char rel[FRAME_KEY_PATH_SIZE + 32];
        art_rel(inv, f, rel, sizeof(rel));
        const bool mask = image_has_colormask(inv, f);
        fprintf(list, "%s\t%d\t%d\t%d\t%d\t%d\t%d\t%s\t%d\t%s\ttodo\n", rel, f->w * scale, f->h * scale, f->w, f->h,
                -f->pos_x * scale, -f->pos_y * scale, mask ? "yes" : "no", inv->frames[f->first].uses, f->path);
        uint8_t *rgba = kit_reference(f, scale, false);
        path_printf(file, sizeof(file), "%s/reference/%s.png", out_dir, rel);
        ok = write_rgba(file, f->w * scale, f->h * scale, rgba);
        free(rgba);
        rgba = kit_guide(f, scale);
        path_printf(file, sizeof(file), "%s/guide/%s.png", out_dir, rel);
        ok = ok && write_rgba(file, f->w * scale, f->h * scale, rgba);
        free(rgba);
        if(mask) {
            rgba = kit_reference(f, scale, true);
            path_printf(file, sizeof(file), "%s/mask-template/%s.mask.png", out_dir, rel);
            ok = ok && write_rgba(file, f->w * scale, f->h * scale, rgba);
            free(rgba);
            masks++;
        }
    }
    free(done);
    fclose(list);
    // Onion-skin sheets of the file's animations
    for(int i = 0; i < inv->count && ok;) {
        int j = i + 1;
        while(j < inv->count && strcmp(inv->frames[j].key.file, inv->frames[i].key.file) == 0 &&
              inv->frames[j].key.anim == inv->frames[i].key.anim) {
            j++;
        }
        if(strcmp(inv->frames[i].key.file, stem) == 0) {
            path_printf(file, sizeof(file), "%s/sheets/%s%u.png", out_dir,
                        inv->frames[i].key.source == FRAME_SOURCE_AF ? "move" : "anim",
                        (unsigned)inv->frames[i].key.anim);
            ok = write_sheet(inv, i, j, file);
            sheets++;
        }
        i = j;
    }
    if(!ok) {
        fprintf(stderr, "hdtool: cannot write the kit to %s\n", out_dir);
        return 2;
    }
    if(frames == 0) {
        fprintf(stderr, "hdtool: no frames of %s in the inventory\n", stem);
        return 1;
    }
    path_printf(file, sizeof(file), "%s/README.txt", out_dir);
    FILE *readme = fopen(file, "wb");
    if(readme == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
        return 2;
    }
    fprintf(readme, KIT_README, stem, scale, scale, scale, stem, stem, stem);
    fclose(readme);
    printf("hdtool: kit for %s at scale %d: %d images to draw (%d frames, %d with a colormask), %d sheets, in %s\n",
           stem, scale, images, frames, masks, sheets, out_dir);
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// mock: a pretend artist's delivery for one game file, to try the art pipeline on
// (docs/hd-remaster/22-phase11-results.md): the originals scaled up and tinted green, so that they are easy to tell
// from the placeholders, with a flat normal map and, where needed, the colormask. A defect breaks the first image in
// one way that validate must catch.

static const char *const mock_defects[] = {"none", "shift", "size", "mask", "normal", "orphan"};
#define MOCK_DEFECTS (int)(sizeof(mock_defects) / sizeof(mock_defects[0]))

// One image of the delivery: the original scaled up, shifted by shift art pixels to the right; mask: the colormask
static uint8_t *mock_image(const hd_frame *f, int scale, int aw, int ah, int shift, bool colormask, bool mask) {
    uint8_t *rgba = calloc((size_t)aw * (size_t)ah, 4);
    for(int y = 0; y < ah; y++) {
        for(int x = 0; x < aw; x++) {
            const int sx = x - shift;
            if(sx < 0 || sx >= f->w * scale) {
                continue;
            }
            const uint8_t index = f->pixels[(y / scale) * f->w + sx / scale];
            uint8_t *px = &rgba[((size_t)y * (size_t)aw + (size_t)x) * 4];
            if(mask) {
                mask_color(index, px);
            } else {
                albedo_color(f, colormask, index, px);
                px[0] = (uint8_t)(px[0] * 3 / 5);
                px[2] = (uint8_t)(px[2] * 3 / 5);
            }
        }
    }
    return rgba;
}

static int cmd_mock(const hd_inventory *inv, const char *file_name, const char *out_dir, int scale, int max_images,
                    int defect) {
    frame_key tmp;
    frame_key_set(&tmp, FRAME_SOURCE_BK, file_name, 0, 0, 0);
    const char *stem = tmp.file;
    char file[1024];
    path_printf(file, sizeof(file), "%s/pack.ini", out_dir);
    make_parent_dirs(file);
    FILE *ini = fopen(file, "wb");
    if(ini == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
        return 2;
    }
    fprintf(ini, "name = \"mock delivery\"\nversion = \"0.1.0\"\nscale = %d\n", scale);
    fclose(ini);
    uint64_t *done = malloc(sizeof(uint64_t) * (size_t)inv->count);
    int images = 0;
    bool ok = true;
    char broken[FRAME_KEY_PATH_SIZE + 32] = "";
    for(int i = 0; i < inv->count && ok && (max_images == 0 || images < max_images); i++) {
        const hd_frame *f = &inv->frames[i];
        if(strcmp(f->key.file, stem) != 0) {
            continue;
        }
        bool seen = false;
        for(int k = 0; k < images && !seen; k++) {
            seen = done[k] == f->key.fingerprint;
        }
        if(seen) {
            continue;
        }
        const bool first = images == 0;
        done[images++] = f->key.fingerprint;
        char rel[FRAME_KEY_PATH_SIZE + 32];
        art_rel(inv, f, rel, sizeof(rel));
        const bool colormask = image_has_colormask(inv, f);
        const bool is_broken = first && defect != 0;
        if(is_broken) {
            path_printf(broken, sizeof(broken), "%s", rel);
        }
        // shift: one original pixel to the right; size: one original pixel too wide
        const int shift = is_broken && defect == 1 ? scale : 0;
        const int aw = f->w * scale + (is_broken && defect == 2 ? scale : 0), ah = f->h * scale;
        uint8_t *rgba = mock_image(f, scale, aw, ah, shift, colormask, false);
        path_printf(file, sizeof(file), "%s/%s.png", out_dir, rel);
        ok = write_rgba(file, aw, ah, rgba);
        // Flat normal map; normal: pointing away from the viewer, which no lit surface does
        uint8_t *n = calloc((size_t)aw * (size_t)ah, 4);
        for(int p = 0; p < aw * ah; p++) {
            if(rgba[(size_t)p * 4 + 3] >= 128) {
                uint8_t *t = &n[(size_t)p * 4];
                t[0] = t[1] = 128;
                t[2] = is_broken && defect == 4 ? 0 : 255;
                t[3] = 255;
            }
        }
        path_printf(file, sizeof(file), "%s/%s.normal.png", out_dir, rel);
        ok = ok && write_rgba(file, aw, ah, n);
        free(n);
        free(rgba);
        if(colormask && !(is_broken && defect == 3)) {
            rgba = mock_image(f, scale, aw, ah, shift, colormask, true);
            path_printf(file, sizeof(file), "%s/%s.mask.png", out_dir, rel);
            ok = ok && write_rgba(file, aw, ah, rgba);
            free(rgba);
        }
        if(is_broken && defect == 5) {
            // Art for a frame the game does not have: next to the first frame's, as a typo in its name would put it
            const char *slash = strrchr(f->path, '/');
            path_printf(file, sizeof(file), "%s/%.*s/sprite999.png", out_dir,
                        slash != NULL ? (int)(slash - f->path) : 0, f->path);
            uint8_t px[4] = {0, 255, 0, 255};
            ok = ok && write_rgba(file, 1, 1, px);
            path_printf(broken, sizeof(broken), "%.*s/sprite999", slash != NULL ? (int)(slash - f->path) : 0, f->path);
        }
    }
    free(done);
    if(!ok) {
        fprintf(stderr, "hdtool: cannot write the delivery to %s\n", out_dir);
        return 2;
    }
    if(images == 0) {
        fprintf(stderr, "hdtool: no frames of %s in the inventory\n", stem);
        return 1;
    }
    printf("hdtool: mock delivery of %d images of %s at scale %d in %s", images, stem, scale, out_dir);
    if(defect != 0) {
        printf("; defect %s in %s", mock_defects[defect], broken);
    }
    printf("\n");
    return 0;
}

// ---------------------------------------------------------------------------------------------------------------
// validate

typedef struct report {
    FILE *out;
    int errors;
    int warnings;
} report;

static void say(report *r, const char *fmt, ...) ATTR_FORMAT_PRINTF(2, 3);

static void say(report *r, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vprintf(fmt, args);
    va_end(args);
    if(r->out != NULL) {
        va_start(args, fmt);
        vfprintf(r->out, fmt, args);
        va_end(args);
    }
}

typedef struct frame_settings {
    int scale;
    int bleed[4]; // left, top, right, bottom, in original pixels
} frame_settings;

static bool read_settings(const char *file, frame_settings *fs, bool pack_level) {
    cfg_opt_t opts[] = {CFG_STR("name", "", CFGF_NONE),       CFG_STR("version", "", CFGF_NONE),
                        CFG_INT("scale", fs->scale, CFGF_NONE), CFG_INT("bleed_left", 0, CFGF_NONE),
                        CFG_INT("bleed_top", 0, CFGF_NONE),   CFG_INT("bleed_right", 0, CFGF_NONE),
                        CFG_INT("bleed_bottom", 0, CFGF_NONE), CFG_END()};
    cfg_t *cfg = cfg_init(opts, CFGF_NONE);
    if(cfg_parse(cfg, file) != CFG_SUCCESS) {
        cfg_free(cfg);
        return false;
    }
    fs->scale = (int)cfg_getint(cfg, "scale");
    if(!pack_level) {
        fs->bleed[0] = (int)cfg_getint(cfg, "bleed_left");
        fs->bleed[1] = (int)cfg_getint(cfg, "bleed_top");
        fs->bleed[2] = (int)cfg_getint(cfg, "bleed_right");
        fs->bleed[3] = (int)cfg_getint(cfg, "bleed_bottom");
    }
    cfg_free(cfg);
    return true;
}

// Sorted list of pack files that frames use, to find orphans.
typedef struct name_set {
    char **names;
    int count;
    int capacity;
} name_set;

static void name_set_add(name_set *set, const char *name) {
    if(set->count == set->capacity) {
        set->capacity = set->capacity ? set->capacity * 2 : 1024;
        set->names = realloc(set->names, sizeof(char *) * (size_t)set->capacity);
    }
    set->names[set->count++] = omf_strdup(name);
}

static int compare_strings(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static bool name_set_has(const name_set *set, const char *name) {
    return bsearch(&name, set->names, (size_t)set->count, sizeof(char *), compare_strings) != NULL;
}

static void find_orphans(const char *dir, const char *rel, const name_set *used, report *r, int *orphans) {
    path p;
    path_from_c(&p, dir);
    list entries;
    list_create(&entries);
    path_glob(&p, &entries, "*");
    iterator it;
    path *entry;
    list_iter_begin(&entries, &it);
    foreach(it, entry) {
        str fn;
        path_filename(entry, &fn);
        const char *name = str_c(&fn);
        if(strcmp(name, ".") != 0 && strcmp(name, "..") != 0) {
            char child_rel[1024];
            path_printf(child_rel, sizeof(child_rel), "%s%s%s", rel, rel[0] ? "/" : "", name);
            if(path_is_directory(entry)) {
                find_orphans(path_c(entry), child_rel, used, r, orphans);
            } else if(strcmp(child_rel, "pack.ini") != 0 && !name_set_has(used, child_rel)) {
                if(*orphans < 20) {
                    say(r, "  orphan: %s (no original frame uses it)\n", child_rel);
                }
                (*orphans)++;
            }
        }
        str_free(&fn);
    }
    list_free(&entries);
}

// Texture cost of one art file (and its colormask)
typedef struct art_cost {
    double original_texels, art_texels, mask_texels, bc7_bytes, rgba_bytes;
} art_cost;

typedef struct budget {
    char file[FRAME_KEY_FILE_SIZE];
    int frames, covered, images;
    art_cost cost;
} budget;

static void cost_add(art_cost *sum, const art_cost *c) {
    sum->original_texels += c->original_texels;
    sum->art_texels += c->art_texels;
    sum->mask_texels += c->mask_texels;
    sum->bc7_bytes += c->bc7_bytes;
    sum->rgba_bytes += c->rgba_bytes;
}

static int budget_index(budget *budgets, int *count, const char *file) {
    for(int i = 0; i < *count; i++) {
        if(strcmp(budgets[i].file, file) == 0) {
            return i;
        }
    }
    budget *b = &budgets[*count];
    memset(b, 0, sizeof(*b));
    path_printf(b->file, sizeof(b->file), "%s", file);
    return (*count)++;
}

static void say_budget_row(report *r, const char *name, int frames, int images, int covered, const art_cost *c) {
    say(r, "%-10s %7d %7d %7d %8.1f%% %12.0f %11.2f %11.1f %11.1f\n", name, frames, images, covered,
        frames ? 100.0 * covered / frames : 100.0, c->original_texels, (c->art_texels + c->mask_texels) / 1e6,
        c->rgba_bytes / (1024.0 * 1024.0), c->bc7_bytes / (1024.0 * 1024.0));
}

static double bc7_size(int w, int h) {
    return (double)((w + 3) / 4) * (double)((h + 3) / 4) * 16.0;
}

// The checks of one art image against its original (hd_art_check.h): silhouette and anchor.
static void check_art_shape(report *r, const char *rel, const hd_frame *f, const frame_settings *fs,
                            const uint8_t *rgba) {
    const hd_art_geometry geo = {
        f->w, f->h, fs->scale, {fs->bleed[0], fs->bleed[1], fs->bleed[2], fs->bleed[3]}
    };
    const double diff = hd_art_silhouette_difference(&geo, f->pixels, rgba);
    if(diff > SILHOUETTE_LIMIT) {
        say(r,
            "  warning: %s.png silhouette differs from the original in as many pixels as %.0f%% of its opaque "
            "ones\n",
            rel, diff * 100.0);
        r->warnings++;
    }
    hd_art_anchor anchor;
    hd_art_find_anchor(&geo, f->pixels, rgba, &anchor);
    if(!anchor.clear) {
        return;
    }
    // Half a pixel may be how the artist drew the edges; a whole pixel or more is art drawn in the wrong place
    const bool whole = abs(anchor.dx2) >= 2 || abs(anchor.dy2) >= 2;
    say(r,
        "  %s: %s.png is drawn %+.1f, %+.1f original pixels off its anchor (moved back, %.0f instead of %.0f "
        "pixels of silhouette differ)\n",
        whole ? "error" : "warning", rel, anchor.dx2 / 2.0, anchor.dy2 / 2.0, anchor.best, anchor.mismatch);
    if(whole) {
        r->errors++;
    } else {
        r->warnings++;
    }
}

// asset: check only the frames of this game file (e.g. FIGHTR0), and say whether it passes; NULL: the whole pack.
static int cmd_validate(const hd_inventory *inv, const char *pack_dir, const char *report_file, const char *asset) {
    report r = {NULL, 0, 0};
    if(report_file != NULL) {
        make_parent_dirs(report_file);
        r.out = fopen(report_file, "wb");
    }
    char file[1024];
    frame_settings pack = {0, {0, 0, 0, 0}};
    path_printf(file, sizeof(file), "%s/pack.ini", pack_dir);
    if(!read_settings(file, &pack, true) || pack.scale < 1) {
        say(&r, "error: %s is missing or has no valid scale\n", file);
        if(r.out != NULL) {
            fclose(r.out);
        }
        return 1;
    }
    if(asset != NULL) {
        say(&r, "HD pack %s, scale %d, asset %s\n\nProblems:\n", pack_dir, pack.scale, asset);
    } else {
        say(&r, "HD pack %s, scale %d\n\nProblems:\n", pack_dir, pack.scale);
    }

    budget budgets[64];
    int budget_count = 0;
    name_set used = {NULL, 0, 0};
    int missing = 0;
    // Each art file is checked once, by the first frame that uses it; frame_art says which one a frame uses
    char **checked = calloc((size_t)inv->count, sizeof(char *));
    art_cost *costs = calloc((size_t)inv->count, sizeof(art_cost));
    int *frame_art = malloc(sizeof(int) * (size_t)inv->count);
    int *frame_budget = malloc(sizeof(int) * (size_t)inv->count);
    int checked_count = 0;

    for(int i = 0; i < inv->count; i++) {
        const hd_frame *f = &inv->frames[i];
        frame_art[i] = -1;
        frame_budget[i] = -1;
        if(asset != NULL && strcmp(f->key.file, asset) != 0) {
            continue;
        }
        frame_budget[i] = budget_index(budgets, &budget_count, f->key.file);
        budget *b = &budgets[frame_budget[i]];
        b->frames++;

        // Resolve: by fingerprint first, then by path key
        char base[1024], rel[1024];
        path_printf(rel, sizeof(rel), "by-fingerprint/%s", f->fingerprint_hex);
        path_printf(base, sizeof(base), "%s/%s", pack_dir, rel);
        path_printf(file, sizeof(file), "%s.png", base);
        if(!file_exists(file)) {
            path_printf(rel, sizeof(rel), "%s", f->path);
            path_printf(base, sizeof(base), "%s/%s", pack_dir, rel);
            path_printf(file, sizeof(file), "%s.png", base);
            if(!file_exists(file)) {
                if(missing < 20) {
                    say(&r, "  missing: %s (fingerprint %s)\n", f->path, f->fingerprint_hex);
                }
                missing++;
                continue;
            }
        }
        b->covered++;

        for(int k = 0; k < checked_count && frame_art[i] < 0; k++) {
            if(strcmp(checked[k], rel) == 0) {
                frame_art[i] = k;
            }
        }
        if(frame_art[i] >= 0) {
            continue;
        }
        frame_art[i] = checked_count;
        art_cost *cost = &costs[checked_count];
        cost->original_texels = (double)f->w * f->h;
        checked[checked_count++] = omf_strdup(rel);

        char used_name[1100];
        path_printf(used_name, sizeof(used_name), "%s.png", rel);
        name_set_add(&used, used_name);
        path_printf(file, sizeof(file), "%s.mask.png", base);
        const bool has_mask = file_exists(file);
        if(has_mask) {
            path_printf(used_name, sizeof(used_name), "%s.mask.png", rel);
            name_set_add(&used, used_name); // belongs to this frame, also if the art itself has a problem
        }
        static const char *const map_suffix[2] = {"normal", "emissive"};
        bool has_map[2];
        for(int m = 0; m < 2; m++) {
            path_printf(file, sizeof(file), "%s.%s.png", base, map_suffix[m]);
            has_map[m] = file_exists(file);
            if(has_map[m]) {
                path_printf(used_name, sizeof(used_name), "%s.%s.png", rel, map_suffix[m]);
                name_set_add(&used, used_name);
            }
        }
        frame_settings fs = pack;
        path_printf(file, sizeof(file), "%s.ini", base);
        if(file_exists(file)) {
            path_printf(used_name, sizeof(used_name), "%s.ini", rel);
            name_set_add(&used, used_name);
            if(!read_settings(file, &fs, false) || fs.scale < 1) {
                say(&r, "  error: %s cannot be read\n", file);
                r.errors++;
                continue;
            }
        }
        path_printf(file, sizeof(file), "%s.png", base);
        int aw = 0, ah = 0;
        uint8_t *rgba = read_rgba(file, &aw, &ah);
        if(rgba == NULL) {
            say(&r, "  error: %s.png cannot be read\n", rel);
            r.errors++;
            continue;
        }
        const int ew = (f->w + fs.bleed[0] + fs.bleed[2]) * fs.scale;
        const int eh = (f->h + fs.bleed[1] + fs.bleed[3]) * fs.scale;
        if(aw != ew || ah != eh) {
            say(&r, "  error: %s.png is %dx%d, expected %dx%d (original %dx%d, scale %d, bleed %d/%d/%d/%d)\n", rel, aw,
                ah, ew, eh, f->w, f->h, fs.scale, fs.bleed[0], fs.bleed[1], fs.bleed[2], fs.bleed[3]);
            r.errors++;
            free(rgba);
            continue;
        }
        check_art_shape(&r, rel, f, &fs, rgba);
        cost->art_texels = (double)aw * ah;
        cost->rgba_bytes = (double)aw * ah * 4.0;
        cost->bc7_bytes = bc7_size(aw, ah);

        path_printf(file, sizeof(file), "%s.mask.png", base);
        if(has_mask) {
            int mw = 0, mh = 0;
            uint8_t *mask = read_rgba(file, &mw, &mh);
            if(mask == NULL || mw != aw || mh != ah) {
                say(&r, "  error: %s.mask.png cannot be read or differs in size from the art\n", rel);
                r.errors++;
            } else {
                cost->mask_texels = (double)mw * mh;
                cost->rgba_bytes += (double)mw * mh * 4.0;
                cost->bc7_bytes += bc7_size(mw, mh);
            }
            free(mask);
        } else if(image_has_colormask(inv, f)) {
            say(&r, "  error: %s.mask.png is missing (the image is drawn with pilot colours)\n", rel);
            r.errors++;
        }
        for(int m = 0; m < 2; m++) {
            if(!has_map[m]) {
                continue;
            }
            path_printf(file, sizeof(file), "%s.%s.png", base, map_suffix[m]);
            int mw = 0, mh = 0;
            uint8_t *map = read_rgba(file, &mw, &mh);
            hd_art_normals normals = {0, 0};
            if(map != NULL && mw == aw && mh == ah && m == 0) {
                hd_art_check_normals(map, rgba, aw * ah, &normals);
            }
            if(map == NULL || mw != aw || mh != ah) {
                say(&r, "  error: %s.%s.png cannot be read or differs in size from the art\n", rel, map_suffix[m]);
                r.errors++;
            } else if(normals.bad > normals.texels * NORMALS_LIMIT) {
                say(&r,
                    "  error: %s.normal.png: %d of %d texels are not normals of length 1 facing the viewer (RGB = "
                    "normal * 0.5 + 0.5)\n",
                    rel, normals.bad, normals.texels);
                r.errors++;
            } else {
                cost->mask_texels += (double)mw * mh;
                cost->rgba_bytes += (double)mw * mh * 4.0;
                cost->bc7_bytes += bc7_size(mw, mh);
            }
            free(map);
        }
        free(rgba);
    }

    // Parallax layers: every image of a set at the scale of the pack, its scene a background of the game
    char scenes[32][16];
    const int scene_count = list_parallax_scenes(pack_dir, scenes, 32);
    for(int s = 0; s < scene_count; s++) {
        if(asset != NULL && strcmp(scenes[s], asset) != 0) {
            continue;
        }
        parallax_set set;
        char rel[256];
        path_printf(rel, sizeof(rel), "parallax/%s/layers.tsv", scenes[s]);
        name_set_add(&used, rel);
        if(!read_parallax_set(pack_dir, scenes[s], &set)) {
            say(&r, "  error: %s is malformed\n", rel);
            continue;
        }
        int bw = 0, bh = 0;
        uint8_t *pixels = NULL;
        vga_palette pal;
        if(!load_background(inv->resource_dir, set.scene, &bw, &bh, &pixels, &pal)) {
            say(&r, "  error: parallax/%s: the game has no background %s.BK\n", set.scene, set.scene);
            continue;
        }
        free(pixels);
        for(int k = 0; k < set.count; k++) {
            path_printf(rel, sizeof(rel), "parallax/%s/%s", set.scene, set.image[k]);
            name_set_add(&used, rel);
            path_printf(file, sizeof(file), "%s/%s", pack_dir, rel);
            int lw = 0, lh = 0;
            uint8_t *layer = read_rgba(file, &lw, &lh);
            if(layer == NULL) {
                say(&r, "  error: %s cannot be read\n", rel);
            } else if(lw != bw * pack.scale || lh != bh * pack.scale) {
                say(&r, "  error: %s is %dx%d, expected %dx%d (background %dx%d, scale %d)\n", rel, lw, lh,
                    bw * pack.scale, bh * pack.scale, bw, bh, pack.scale);
            }
            free(layer);
        }
    }
    if(scene_count > 0) {
        printf("hdtool: %d backgrounds with parallax layers\n", scene_count);
    }

    // HUD theme
    char *hud_text = NULL;
    const int hud = asset == NULL ? read_hud_theme(pack_dir, &hud_text) : 0;
    if(hud != 0) {
        name_set_add(&used, "hud.tsv");
    }
    if(hud < 0) {
        say(&r, "  error: hud.tsv is malformed\n");
    } else if(hud > 0) {
        printf("hdtool: a HUD theme\n");
    }
    free(hud_text);

    qsort(used.names, (size_t)used.count, sizeof(char *), compare_strings);
    int orphans = 0;
    if(asset == NULL) {
        find_orphans(pack_dir, "", &used, &r, &orphans);
    } else {
        // Only the asset's own folder: art under by-fingerprint/ may belong to other files
        for(int k = 0; k < 2; k++) {
            char rel[64];
            path_printf(rel, sizeof(rel), "%s/%s", k == 0 ? "af" : "bk", asset);
            path_printf(file, sizeof(file), "%s/%s", pack_dir, rel);
            find_orphans(file, rel, &used, &r, &orphans);
        }
    }
    if(missing > 20 || orphans > 20) {
        say(&r, "  (only the first 20 missing frames and orphans are listed)\n");
    }
    if(missing == 0 && orphans == 0 && r.errors == 0 && r.warnings == 0) {
        say(&r, "  none\n");
    }

    // Coverage and budget. A file's row is what loading that file needs: all images its frames use, also those
    // shared with other files. The total counts every image once.
    int *stamp = calloc((size_t)checked_count + 1, sizeof(int));
    for(int b = 0; b < budget_count; b++) {
        for(int i = 0; i < inv->count; i++) {
            const int k = frame_art[i];
            if(frame_budget[i] == b && k >= 0 && stamp[k] != b + 1) {
                stamp[k] = b + 1;
                budgets[b].images++;
                cost_add(&budgets[b].cost, &costs[k]);
            }
        }
    }
    free(stamp);
    say(&r, "\nCoverage and texture budget per file, as loaded on its own (art, colormasks and lighting maps at the "
            "pack's\n"
            "resolution; BC7 = 1 byte per texel in 4x4 blocks; images shared between files count in each):\n");
    say(&r, "%-10s %7s %7s %7s %9s %12s %11s %11s %11s\n", "file", "frames", "images", "covered", "coverage",
        "orig texels", "art Mtex", "RGBA8 MB", "BC7 MB");
    int total_frames = 0, total_covered = 0;
    art_cost total;
    memset(&total, 0, sizeof(total));
    for(int b = 0; b < budget_count; b++) {
        say_budget_row(&r, budgets[b].file, budgets[b].frames, budgets[b].images, budgets[b].covered, &budgets[b].cost);
        total_frames += budgets[b].frames;
        total_covered += budgets[b].covered;
    }
    for(int k = 0; k < checked_count; k++) {
        cost_add(&total, &costs[k]);
    }
    say_budget_row(&r, "all", total_frames, checked_count, total_covered, &total);
    say(&r, "\nFor other scales, without bleed: albedo texels = %.0f x scale^2 (4x: %.0f MB, 6x: %.0f MB, 8x: %.0f MB "
            "in BC7, colormasks extra).\n",
        total.original_texels, total.original_texels * 16 / (1024.0 * 1024.0),
        total.original_texels * 36 / (1024.0 * 1024.0), total.original_texels * 64 / (1024.0 * 1024.0));
    say(&r, "\n%d images are used both with pilot colours and with ordinary colours (in scenes that do not load pilot\n"
            "colours); their colormask only applies where pilot colours are loaded.\n",
        inv->mixed);
    say(&r, "\nResult: %d of %d frames covered (%d missing), %d errors, %d warnings, %d orphans\n", total_covered,
        total_frames, missing, r.errors, r.warnings, orphans);
    if(asset != NULL) {
        // The exit gate of an asset (docs/hd-remaster/22-phase11-results.md): every frame covered, no errors or
        // orphans; warnings need a look in the viewer
        if(total_frames == 0) {
            say(&r, "Asset %s: UNKNOWN (no frames of that name)\n", asset);
        } else if(r.errors > 0 || orphans > 0) {
            say(&r, "Asset %s: FAIL (%d errors, %d orphans)\n", asset, r.errors, orphans);
        } else if(missing > 0) {
            say(&r, "Asset %s: IN PROGRESS (%d of %d frames covered)\n", asset, total_covered, total_frames);
        } else if(r.warnings > 0) {
            say(&r, "Asset %s: PASS, %d warnings to review in the viewer\n", asset, r.warnings);
        } else {
            say(&r, "Asset %s: PASS\n", asset);
        }
    }

    for(int k = 0; k < checked_count; k++) {
        omf_free(checked[k]);
    }
    free(checked);
    free(costs);
    free(frame_art);
    free(frame_budget);
    for(int k = 0; k < used.count; k++) {
        omf_free(used.names[k]);
    }
    free(used.names);
    if(r.out != NULL) {
        fclose(r.out);
    }
    return (missing == 0 && r.errors == 0 && orphans == 0 && total_frames > 0) ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------------------------
// pack: per game file, all art in one KTX2 texture array (RGBA8 sRGB, premultiplied alpha), the colormasks in a
// second one with the same layout, and an index that says where each frame is. Normal and emissive maps
// (docs/hd-remaster/19-phase8-results.md) get arrays of their own with the same layout too, linear and
// premultiplied by the art's alpha like the art; images without one are transparent there.

#define PACK_KINDS 4
static const char *const pack_kind_suffix[PACK_KINDS] = {"", ".mask", ".normal", ".emissive"};

#define PACK_PAGE_SIZE 4096 // largest page; smaller files get the smallest power of two (from 256) that holds them
#define PACK_GUTTER 2 // transparent texels around each image, so filtering never picks up a neighbour

typedef struct pack_image {
    int frame;    // first frame that uses it
    char rel[FRAME_KEY_PATH_SIZE + 32]; // art file in the pack, without ".png"
    int w, h;
    int page, x, y;
    bool mask;
    bool has[PACK_KINDS]; // art, colormask, normal map, emissive map
} pack_image;

static void put_u32(FILE *out, uint32_t v) {
    uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    fwrite(b, 1, 4, out);
}

static void put_u64(FILE *out, uint64_t v) {
    put_u32(out, (uint32_t)v);
    put_u32(out, (uint32_t)(v >> 32));
}

// KTX 2.0, one mip level, `layers` array layers of `size` x `size` RGBA8 texels: sRGB (vkFormat 43) or linear (37),
// data descriptor flags premultiplied alpha. No supercompression, no key/value data.
static bool write_ktx2(const char *file, int size, int layers, uint8_t *const *pages, bool srgb) {
    make_parent_dirs(file);
    FILE *out = fopen(file, "wb");
    if(out == NULL) {
        return false;
    }
    static const uint8_t id[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    const uint32_t dfd_block = 24 + 16 * 4;
    const uint32_t dfd_size = 4 + dfd_block;
    const uint32_t dfd_offset = 12 + 4 * 9 + 32 + 24; // after the header, index and one level entry
    const uint64_t level_offset = (dfd_offset + dfd_size + 3) & ~3u;
    const uint64_t layer_bytes = (uint64_t)size * (uint64_t)size * 4;
    const uint64_t level_bytes = layer_bytes * (uint64_t)layers;
    fwrite(id, 1, sizeof(id), out);
    put_u32(out, srgb ? 43 : 37); // VK_FORMAT_R8G8B8A8_SRGB or _UNORM
    put_u32(out, 1);              // typeSize
    put_u32(out, (uint32_t)size);
    put_u32(out, (uint32_t)size);
    put_u32(out, 0);                // pixelDepth
    put_u32(out, (uint32_t)layers); // layerCount: a texture array, also with one page
    put_u32(out, 1);                // faceCount
    put_u32(out, 1);                // levelCount
    put_u32(out, 0);                // supercompressionScheme
    put_u32(out, dfd_offset);
    put_u32(out, dfd_size);
    put_u32(out, 0); // kvdByteOffset
    put_u32(out, 0); // kvdByteLength
    put_u64(out, 0); // sgdByteOffset
    put_u64(out, 0); // sgdByteLength
    put_u64(out, level_offset);
    put_u64(out, level_bytes);
    put_u64(out, level_bytes);
    // Data format descriptor: one basic block
    put_u32(out, dfd_size);
    put_u32(out, 0);                                                    // vendor 0 (Khronos), descriptor type 0 (basic)
    put_u32(out, 2 | (dfd_block << 16));                                // version 2, block size
    put_u32(out, 1 | (1 << 8) | ((srgb ? 2u : 1u) << 16) | (1u << 24)); // RGBSDA, BT.709, sRGB/linear, premultiplied
    put_u32(out, 0);                                                    // texel block 1x1x1x1
    put_u32(out, 4);                                                    // 4 bytes per texel, one plane
    put_u32(out, 0);
    static const uint8_t channels[4] = {0, 1, 2, 15 | 0x10}; // R, G, B, A (alpha is linear)
    for(int c = 0; c < 4; c++) {
        put_u32(out, (uint32_t)(c * 8) | (7u << 16) | ((uint32_t)channels[c] << 24));
        put_u32(out, 0);   // sample position
        put_u32(out, 0);   // lower
        put_u32(out, 255); // upper
    }
    for(uint64_t pad = dfd_offset + dfd_size; pad < level_offset; pad++) {
        fputc(0, out);
    }
    bool ok = true;
    for(int l = 0; l < layers && ok; l++) {
        ok = fwrite(pages[l], 1, (size_t)layer_bytes, out) == (size_t)layer_bytes;
    }
    return fclose(out) == 0 && ok;
}

static int compare_by_height(const void *a, const void *b) {
    const pack_image *ia = a, *ib = b;
    if(ia->h != ib->h) {
        return ib->h - ia->h;
    }
    return ia->frame - ib->frame;
}

// partial: frames without art are left out (the game draws the original for them); else they are an error.
static int pack_file(const hd_inventory *inv, const char *pack_dir, const char *out_dir, const char *file_stem,
                     FILE *index, double *bytes, bool partial) {
    pack_image *images = calloc((size_t)inv->count, sizeof(pack_image));
    int count = 0;
    char file[1024];
    for(int i = 0; i < inv->count; i++) {
        const hd_frame *f = &inv->frames[i];
        if(strcmp(f->key.file, file_stem) != 0) {
            continue;
        }
        bool seen = false;
        for(int k = 0; k < count && !seen; k++) {
            seen = inv->frames[images[k].frame].key.fingerprint == f->key.fingerprint;
        }
        if(seen) {
            continue;
        }
        pack_image *img = &images[count];
        img->frame = i;
        path_printf(img->rel, sizeof(img->rel), "by-fingerprint/%s", f->fingerprint_hex);
        path_printf(file, sizeof(file), "%s/%s.png", pack_dir, img->rel);
        if(!file_exists(file)) {
            path_printf(img->rel, sizeof(img->rel), "%s", f->path);
            path_printf(file, sizeof(file), "%s/%s.png", pack_dir, img->rel);
        }
        png_image probe;
        memset(&probe, 0, sizeof(probe));
        probe.version = PNG_IMAGE_VERSION;
        if(!png_image_begin_read_from_file(&probe, file)) {
            if(partial) {
                continue;
            }
            fprintf(stderr, "hdtool: %s has no art (run validate first)\n", f->path);
            free(images);
            return 1;
        }
        img->w = (int)probe.width;
        img->h = (int)probe.height;
        png_image_free(&probe);
        img->has[0] = true;
        for(int kind = 1; kind < PACK_KINDS; kind++) {
            path_printf(file, sizeof(file), "%s/%s%s.png", pack_dir, img->rel, pack_kind_suffix[kind]);
            img->has[kind] = file_exists(file);
        }
        img->mask = img->has[1];
        if(img->w + 2 * PACK_GUTTER > PACK_PAGE_SIZE || img->h + 2 * PACK_GUTTER > PACK_PAGE_SIZE) {
            fprintf(stderr, "hdtool: %s is %dx%d, larger than an atlas page\n", f->path, img->w, img->h);
            free(images);
            return 1;
        }
        count++;
    }
    // Arrays of an earlier pack run that this one may not write
    for(int kind = 0; kind < PACK_KINDS; kind++) {
        path_printf(file, sizeof(file), "%s/%s%s.ktx2", out_dir, file_stem, pack_kind_suffix[kind]);
        remove(file);
    }
    if(count == 0) {
        bool known = false;
        for(int i = 0; i < inv->count && !known; i++) {
            known = strcmp(inv->frames[i].key.file, file_stem) == 0;
        }
        free(images);
        if(!known) {
            fprintf(stderr, "hdtool: no frames of %s in the inventory\n", file_stem);
            return 1;
        }
        printf("hdtool: %s: no art yet\n", file_stem);
        return 0;
    }

    // Shelf packing, tallest first
    qsort(images, (size_t)count, sizeof(pack_image), compare_by_height);
    int page_size = 256;
    int pages = 0;
    bool any_kind[PACK_KINDS] = {true, false, false, false};
    for(;; page_size *= 2) {
        int page = 0, x = 0, y = 0, shelf = 0;
        bool fits = true;
        for(int k = 0; k < count && fits; k++) {
            pack_image *img = &images[k];
            const int w = img->w + 2 * PACK_GUTTER;
            const int h = img->h + 2 * PACK_GUTTER;
            fits = w <= page_size && h <= page_size;
            if(x + w > page_size) {
                x = 0;
                y += shelf;
                shelf = 0;
            }
            if(y + h > page_size) {
                page++;
                x = y = shelf = 0;
            }
            img->page = page;
            img->x = x + PACK_GUTTER;
            img->y = y + PACK_GUTTER;
            x += w;
            shelf = h > shelf ? h : shelf;
            for(int kind = 1; kind < PACK_KINDS; kind++) {
                any_kind[kind] = any_kind[kind] || img->has[kind];
            }
        }
        pages = page + 1;
        if((fits && pages == 1) || page_size == PACK_PAGE_SIZE) {
            break;
        }
    }
    const size_t page_bytes = (size_t)page_size * (size_t)page_size * 4;

    for(int kind = 0; kind < PACK_KINDS; kind++) {
        if(!any_kind[kind]) {
            continue;
        }
        uint8_t **data = calloc((size_t)pages, sizeof(uint8_t *));
        bool ok = true;
        for(int p = 0; p < pages && ok; p++) {
            data[p] = calloc(page_bytes, 1);
            ok = data[p] != NULL;
        }
        for(int k = 0; k < count && ok; k++) {
            const pack_image *img = &images[k];
            if(!img->has[kind]) {
                continue;
            }
            path_printf(file, sizeof(file), "%s/%s%s.png", pack_dir, img->rel, pack_kind_suffix[kind]);
            int w = 0, h = 0;
            uint8_t *rgba = read_rgba(file, &w, &h);
            if(rgba == NULL || w != img->w || h != img->h) {
                fprintf(stderr, "hdtool: cannot read %s\n", file);
                free(rgba);
                ok = false;
                break;
            }
            for(int row = 0; row < h; row++) {
                uint8_t *dst = data[img->page] + (((size_t)(img->y + row)) * (size_t)page_size + (size_t)img->x) * 4;
                const uint8_t *src = rgba + (size_t)row * (size_t)w * 4;
                for(int col = 0; col < w; col++) {
                    const unsigned a = src[col * 4 + 3];
                    for(int ch = 0; ch < 3; ch++) {
                        dst[col * 4 + ch] = (uint8_t)((src[col * 4 + ch] * a + 127) / 255); // premultiply
                    }
                    dst[col * 4 + 3] = (uint8_t)a;
                }
            }
            free(rgba);
        }
        if(ok) {
            path_printf(file, sizeof(file), "%s/%s%s.ktx2", out_dir, file_stem, pack_kind_suffix[kind]);
            ok = write_ktx2(file, page_size, pages, data, kind < 2);
            *bytes += (double)page_bytes * pages;
        }
        for(int p = 0; p < pages; p++) {
            free(data[p]);
        }
        free(data);
        if(!ok) {
            free(images);
            return 1;
        }
    }

    // Index: every frame of the file, frames with the same image share a rectangle
    for(int i = 0; i < inv->count; i++) {
        const hd_frame *f = &inv->frames[i];
        if(strcmp(f->key.file, file_stem) != 0) {
            continue;
        }
        for(int k = 0; k < count; k++) {
            const pack_image *img = &images[k];
            if(inv->frames[img->frame].key.fingerprint == f->key.fingerprint) {
                fprintf(index, "%s\t%s\t%s\t%d\t%d\t%d\t%d\t%d\t%d\n", f->path, f->fingerprint_hex, file_stem,
                        img->page, img->x, img->y, img->w, img->h, img->mask ? 1 : 0);
                break;
            }
        }
    }
    printf("hdtool: %s: %d images on %d page(s) of %dx%d%s%s%s\n", file_stem, count, pages, page_size, page_size,
           any_kind[1] ? ", with colormask" : "", any_kind[2] ? ", normal map" : "",
           any_kind[3] ? ", emissive map" : "");
    free(images);
    return 0;
}

// Parallax layers of a scene: PLX-<scene>.ktx2, the layers one above the other on as few pages as possible, and
// their lines in parallax.tsv (by the fingerprint of the scene's background in the game).
static int pack_parallax(const hd_inventory *inv, const char *pack_dir, const char *out_dir, const char *scene,
                         FILE *index, double *bytes) {
    parallax_set set;
    if(!read_parallax_set(pack_dir, scene, &set)) {
        return 1;
    }
    int bw, bh;
    uint8_t *background;
    vga_palette pal;
    if(!load_background(inv->resource_dir, scene, &bw, &bh, &background, &pal)) {
        return 1;
    }
    char hex[FRAME_FINGERPRINT_HEX_SIZE];
    frame_fingerprint_hex(frame_fingerprint(bw, bh, -1, background), hex);
    free(background);

    char file[1024];
    uint8_t *images[PARALLAX_MAX_LAYERS] = {0};
    int w = 0, h = 0;
    bool ok = true;
    for(int k = 0; k < set.count && ok; k++) {
        path_printf(file, sizeof(file), "%s/parallax/%s/%s", pack_dir, scene, set.image[k]);
        int lw, lh;
        images[k] = read_rgba(file, &lw, &lh);
        ok = images[k] != NULL && (k == 0 || (lw == w && lh == h));
        w = lw;
        h = lh;
        if(!ok) {
            fprintf(stderr, "hdtool: %s cannot be read or differs in size from the first layer\n", file);
        }
    }
    int page_size = 256;
    while(ok && page_size < w + 2 * PACK_GUTTER && page_size < PACK_PAGE_SIZE) {
        page_size *= 2;
    }
    while(ok && page_size < h + 2 * PACK_GUTTER && page_size < PACK_PAGE_SIZE) {
        page_size *= 2;
    }
    ok = ok && w + 2 * PACK_GUTTER <= page_size && h + 2 * PACK_GUTTER <= page_size;
    const int per_page = ok ? (page_size - PACK_GUTTER) / (h + PACK_GUTTER) : 1;
    const int pages = (set.count + per_page - 1) / per_page;
    uint8_t *data[PARALLAX_MAX_LAYERS] = {0};
    const size_t page_bytes = (size_t)page_size * (size_t)page_size * 4;
    for(int p = 0; p < pages && ok; p++) {
        data[p] = calloc(1, page_bytes);
    }
    for(int k = 0; k < set.count && ok; k++) {
        const int page = k / per_page;
        const int y0 = PACK_GUTTER + (k % per_page) * (h + PACK_GUTTER);
        for(int row = 0; row < h; row++) {
            uint8_t *dst = data[page] + ((size_t)(y0 + row) * (size_t)page_size + PACK_GUTTER) * 4;
            const uint8_t *src = images[k] + (size_t)row * (size_t)w * 4;
            for(int col = 0; col < w; col++) {
                const unsigned a = src[col * 4 + 3];
                for(int ch = 0; ch < 3; ch++) {
                    dst[col * 4 + ch] = (uint8_t)((src[col * 4 + ch] * a + 127) / 255); // premultiply
                }
                dst[col * 4 + 3] = (uint8_t)a;
            }
        }
        fprintf(index, "%s\tPLX-%s\t%d\t%d\t%d\t%d\t%d\t%d\n", hex, scene, page, PACK_GUTTER, y0, w, h, set.depth[k]);
    }
    if(ok) {
        path_printf(file, sizeof(file), "%s/PLX-%s.ktx2", out_dir, scene);
        ok = write_ktx2(file, page_size, pages, data, true);
        *bytes += (double)page_bytes * pages;
        printf("hdtool: %s: %d parallax layers on %d page(s) of %dx%d\n", scene, set.count, pages, page_size,
               page_size);
    }
    for(int k = 0; k < PARALLAX_MAX_LAYERS; k++) {
        free(images[k]);
        free(data[k]);
    }
    return ok ? 0 : 1;
}

// Lines of an index file (atlas.tsv, parallax.tsv) whose texture (third field) is not one of the names: the lines
// of the files that an update leaves as they are. With prefix, a texture matches a name as prefix + name.
static char *kept_index_lines(const char *file, int nfiles, char **names, const char *prefix) {
    FILE *in = fopen(file, "rb");
    if(in == NULL) {
        return omf_strdup("");
    }
    size_t size = 0, cap = 4096;
    char *out = malloc(cap);
    out[0] = '\0';
    char line[512];
    while(fgets(line, sizeof(line), in) != NULL) {
        if(line[0] == '#') {
            continue;
        }
        const char *tab1 = strchr(line, '\t');
        const char *tab2 = tab1 != NULL ? strchr(tab1 + 1, '\t') : NULL;
        const char *tab3 = tab2 != NULL ? strchr(tab2 + 1, '\t') : NULL;
        if(tab3 == NULL) {
            continue;
        }
        char texture[64];
        path_printf(texture, sizeof(texture), "%.*s", (int)(tab3 - tab2 - 1), tab2 + 1);
        bool named = false;
        for(int i = 0; i < nfiles && !named; i++) {
            frame_key tmp;
            frame_key_set(&tmp, FRAME_SOURCE_BK, names[i], 0, 0, 0);
            char name[64];
            path_printf(name, sizeof(name), "%s%s", prefix, tmp.file);
            named = strcmp(texture, name) == 0;
        }
        if(!named) {
            const size_t len = strlen(line);
            while(size + len + 1 > cap) {
                cap *= 2;
                out = realloc(out, cap);
            }
            memcpy(out + size, line, len + 1);
            size += len;
        }
    }
    fclose(in);
    return out;
}

// partial: frames without art are left out. update: only the files named are packed again; the index lines and
// arrays of the other files in out_dir stay.
static int cmd_pack(const hd_inventory *inv, const char *pack_dir, const char *out_dir, int nfiles, char **files,
                    bool partial, bool update) {
    make_dirs(out_dir);
    char file[1024];
    path_printf(file, sizeof(file), "%s/atlas.tsv", out_dir);
    char *kept_atlas = update ? kept_index_lines(file, nfiles, files, "") : omf_strdup("");
    path_printf(file, sizeof(file), "%s/parallax.tsv", out_dir);
    char *kept_parallax = update ? kept_index_lines(file, nfiles, files, "PLX-") : omf_strdup("");
    path_printf(file, sizeof(file), "%s/atlas.tsv", out_dir);
    FILE *index = fopen(file, "wb");
    if(index == NULL) {
        fprintf(stderr, "hdtool: cannot write %s\n", file);
        omf_free(kept_atlas);
        omf_free(kept_parallax);
        return 2;
    }
    fprintf(index, "# path\tfingerprint\ttexture\tlayer\tx\ty\twidth\theight\tcolormask\n");
    fputs(kept_atlas, index);
    omf_free(kept_atlas);
    double bytes = 0;
    int ret = 0;
    if(nfiles > 0) {
        for(int i = 0; i < nfiles && ret == 0; i++) {
            char stem[FRAME_KEY_FILE_SIZE];
            frame_key tmp;
            frame_key_set(&tmp, FRAME_SOURCE_BK, files[i], 0, 0, 0); // upper case, without extension
            path_printf(stem, sizeof(stem), "%s", tmp.file);
            ret = pack_file(inv, pack_dir, out_dir, stem, index, &bytes, partial);
        }
    } else {
        // Every game file, in inventory order
        for(int i = 0; i < inv->count && ret == 0; i++) {
            if(i == 0 || strcmp(inv->frames[i].key.file, inv->frames[i - 1].key.file) != 0) {
                ret = pack_file(inv, pack_dir, out_dir, inv->frames[i].key.file, index, &bytes, partial);
            }
        }
    }
    fclose(index);

    // Parallax layers: of the scenes named, or of all
    char scenes[32][16];
    const int scene_count = ret == 0 ? list_parallax_scenes(pack_dir, scenes, 32) : 0;
    path_printf(file, sizeof(file), "%s/parallax.tsv", out_dir);
    remove(file);
    if(scene_count > 0 || kept_parallax[0] != '\0') {
        FILE *plx = fopen(file, "wb");
        if(plx == NULL) {
            fprintf(stderr, "hdtool: cannot write %s\n", file);
            omf_free(kept_parallax);
            return 2;
        }
        fprintf(plx, "# background fingerprint\ttexture\tlayer\tx\ty\twidth\theight\tdepth (1000 = playfield)\n");
        fputs(kept_parallax, plx);
        for(int s = 0; s < scene_count && ret == 0; s++) {
            bool named = nfiles == 0;
            for(int i = 0; i < nfiles && !named; i++) {
                frame_key tmp;
                frame_key_set(&tmp, FRAME_SOURCE_BK, files[i], 0, 0, 0);
                named = strcmp(tmp.file, scenes[s]) == 0;
            }
            if(named) {
                ret = pack_parallax(inv, pack_dir, out_dir, scenes[s], plx, &bytes);
            }
        }
        fclose(plx);
    }
    omf_free(kept_parallax);
    // HUD theme: copied as it is
    path_printf(file, sizeof(file), "%s/hud.tsv", out_dir);
    remove(file);
    char *hud_text = NULL;
    const int hud = ret == 0 ? read_hud_theme(pack_dir, &hud_text) : 0;
    if(hud < 0) {
        fprintf(stderr, "hdtool: %s/hud.tsv is malformed\n", pack_dir);
        ret = 2;
    } else if(hud > 0) {
        FILE *out = fopen(file, "wb");
        if(out == NULL) {
            fprintf(stderr, "hdtool: cannot write %s\n", file);
            ret = 2;
        } else {
            fputs(hud_text, out);
            fclose(out);
            printf("hdtool: HUD theme copied to %s\n", file);
        }
    }
    free(hud_text);

    if(ret == 0) {
        printf("hdtool: %.1f MB of RGBA8 texture arrays in %s\n", bytes / (1024.0 * 1024.0), out_dir);
    }
    return ret;
}

// ---------------------------------------------------------------------------------------------------------------
// check-keys: load every file with the game's own loaders (af_create, bk_create) and compare the frame key each
// sprite gets at runtime with the inventory. Both must name the same frames with the same fingerprints, or HD art
// would be looked up under the wrong name.

typedef struct key_check {
    const hd_inventory *inv;
    char *matched; // per inventory frame
    int game_frames;
    int mismatches;
} key_check;

static void check_sprite(key_check *kc, const sprite *sp) {
    if(sp == NULL || sp->data == NULL) {
        return; // no image: needs no art
    }
    char path_key[FRAME_KEY_PATH_SIZE];
    if(!frame_key_path(&sp->key, path_key, sizeof(path_key))) {
        printf("  sprite without a frame key\n");
        kc->mismatches++;
        return;
    }
    kc->game_frames++;
    int i = hd_inventory_find_path(kc->inv, path_key);
    if(i < 0) {
        printf("  %s: loaded by the game, not in the inventory\n", path_key);
        kc->mismatches++;
        return;
    }
    const hd_frame *f = &kc->inv->frames[i];
    const vec2i size = sprite_get_size(sp);
    if(f->key.fingerprint != sp->key.fingerprint || f->key.fingerprint != sprite_original_fingerprint(sp) ||
       f->w != size.x || f->h != size.y || f->pos_x != sp->pos.x || f->pos_y != sp->pos.y) {
        printf("  %s: game and inventory differ\n", path_key);
        kc->mismatches++;
    }
    kc->matched[i]++;
}

static void check_animation(key_check *kc, animation *ani) {
    for(int s = 0; s < animation_get_sprite_count(ani); s++) {
        check_sprite(kc, animation_get_sprite(ani, s));
    }
}

static int cmd_check_keys(const hd_inventory *inv, const char *resource_dir) {
    key_check kc = {inv, calloc((size_t)inv->count + 1, 1), 0, 0};
    modmanager_set_allowed(false); // original frames only
    char done[64][FRAME_KEY_FILE_SIZE];
    int done_count = 0;
    for(int i = 0; i < inv->count; i++) {
        const hd_frame *f = &inv->frames[i];
        bool seen = false;
        for(int d = 0; d < done_count && !seen; d++) {
            seen = strcmp(done[d], f->key.file) == 0;
        }
        if(seen || done_count == 64) {
            continue;
        }
        path_printf(done[done_count++], FRAME_KEY_FILE_SIZE, "%s", f->key.file);
        char filename[1024];
        path_printf(filename, sizeof(filename), "%s/%s.%s", resource_dir, f->key.file,
                    f->key.source == FRAME_SOURCE_AF ? "AF" : "BK");
        path p;
        path_from_c(&p, filename);
        str name;
        str_from_c(&name, f->key.file);
        if(f->key.source == FRAME_SOURCE_AF) {
            sd_af_file sdaf;
            sd_af_create(&sdaf);
            if(sd_af_load(&sdaf, &p) == SD_SUCCESS) {
                af a;
                af_create(&a, &sdaf, &name);
                for(int m = 0; m < MAX_AF_MOVES; m++) {
                    af_move *move = af_get_move(&a, m);
                    if(move != NULL) {
                        check_animation(&kc, &move->ani);
                    }
                }
                af_free(&a);
            } else {
                printf("  cannot load %s\n", filename);
                kc.mismatches++;
            }
            sd_af_free(&sdaf);
        } else {
            sd_bk_file sdbk;
            sd_bk_create(&sdbk);
            if(sd_bk_load(&sdbk, &p) == SD_SUCCESS) {
                // The sprite part of bk_create(), which also looks up mod backgrounds (needs an initialised
                // mod manager): the same calls in the same order. Later animations refer to sprites of earlier
                // ones, so all stay alive until the end, as in the game.
                array sprites;
                array_create(&sprites);
                bk_info *infos = calloc(MAX_BK_ANIMS, sizeof(bk_info));
                bool loaded[MAX_BK_ANIMS] = {false};
                for(int a = 0; a < MAX_BK_ANIMS; a++) {
                    sd_bk_anim *bka = sd_bk_get_anim(&sdbk, a);
                    if(bka != NULL) {
                        bk_info_create(&name, &infos[a], &sprites, (void *)bka, a);
                        loaded[a] = true;
                        check_animation(&kc, &infos[a].ani);
                    }
                }
                for(int a = 0; a < MAX_BK_ANIMS; a++) {
                    if(loaded[a]) {
                        bk_info_free(&infos[a]);
                    }
                }
                free(infos);
                array_free(&sprites);
            } else {
                printf("  cannot load %s\n", filename);
                kc.mismatches++;
            }
            sd_bk_free(&sdbk);
        }
        str_free(&name);
    }
    int unmatched = 0;
    for(int i = 0; i < inv->count; i++) {
        if(kc.matched[i] != 1) {
            if(unmatched < 20) {
                printf("  %s: in the inventory, loaded %d times by the game\n", inv->frames[i].path, kc.matched[i]);
            }
            unmatched++;
        }
    }
    free(kc.matched);
    printf("hdtool: the game loads %d frames with images; inventory %d; %d differ, %d not matched once\n",
           kc.game_frames, inv->count, kc.mismatches, unmatched);
    return (kc.mismatches == 0 && unmatched == 0 && kc.game_frames == inv->count) ? 0 : 1;
}

// ---------------------------------------------------------------------------------------------------------------

static int usage(void) {
    fprintf(stderr, "usage:\n"
                    "  hdtool inventory   <resource dir> <out.tsv>\n"
                    "  hdtool export      <resource dir> <out dir>\n"
                    "  hdtool placeholder <resource dir> <pack dir> [scale: 2, 4 or 8; default 4] [--normals] "
                    "[--parallax] [--hud]\n"
                    "  hdtool remaster    <resource dir> <pack dir> <scale: 2, 4 or 8> <file...>\n"
                    "  hdtool kit         <resource dir> <file> <out dir> [scale: 1 to 8; default 4]\n"
                    "  hdtool mock        <resource dir> <file> <pack dir> [scale] [--images N] "
                    "[--defect shift|size|mask|normal|orphan]\n"
                    "  hdtool validate    <resource dir> <pack dir> [report.txt] [--asset <file>]\n"
                    "  hdtool check-keys  <resource dir>\n"
                    "  hdtool pack        <resource dir> <pack dir> <out dir> [--partial] [--update] [file...]\n");
    return 2;
}

int main(int argc, char *argv[]) {
    if(argc < 3) {
        return usage();
    }
    const char *cmd = argv[1];
    hd_inventory inv;
    if(!hd_inventory_load(&inv, argv[2])) {
        fprintf(stderr, "hdtool: no game data found in %s\n", argv[2]);
        return 2;
    }
    int ret;
    if(strcmp(cmd, "inventory") == 0 && argc == 4) {
        ret = cmd_inventory(&inv, argv[3]);
    } else if(strcmp(cmd, "export") == 0 && argc == 4) {
        ret = cmd_export(&inv, argv[3]);
    } else if(strcmp(cmd, "placeholder") == 0 && argc >= 4 && argc <= 8) {
        bool normals = false, parallax = false, hud = false, args_ok = true;
        int scale = 4, numbers = 0;
        for(int i = 4; i < argc; i++) {
            if(strcmp(argv[i], "--normals") == 0) {
                normals = true;
            } else if(strcmp(argv[i], "--parallax") == 0) {
                parallax = true;
            } else if(strcmp(argv[i], "--hud") == 0) {
                hud = true;
            } else {
                scale = atoi(argv[i]);
                args_ok = args_ok && numbers++ == 0;
            }
        }
        if(args_ok && (scale == 2 || scale == 4 || scale == 8)) {
            ret = cmd_placeholder(&inv, argv[3], scale, normals);
            if(ret == 0 && parallax) {
                ret = placeholder_parallax(argv[2], argv[3], scale);
            }
            if(ret == 0 && hud) {
                ret = placeholder_hud(argv[3]);
            }
        } else {
            ret = usage();
        }
    } else if(strcmp(cmd, "remaster") == 0 && argc >= 6) {
        const int scale = atoi(argv[4]);
        ret = scale == 2 || scale == 4 || scale == 8 ? cmd_remaster(&inv, argv[2], argv[3], scale, argc - 5, &argv[5])
                                                     : usage();
    } else if(strcmp(cmd, "pack") == 0 && argc >= 5) {
        // Options first, then the files
        bool partial = false, update = false;
        int first = 5;
        for(; first < argc && argv[first][0] == '-'; first++) {
            if(strcmp(argv[first], "--partial") == 0) {
                partial = true;
            } else if(strcmp(argv[first], "--update") == 0) {
                update = true;
            } else {
                break;
            }
        }
        if((first < argc && argv[first][0] == '-') || (update && first == argc)) {
            ret = usage(); // an unknown option, or --update without files
        } else {
            ret = cmd_pack(&inv, argv[3], argv[4], argc - first, argv + first, partial, update);
        }
    } else if(strcmp(cmd, "kit") == 0 && (argc == 5 || argc == 6)) {
        const int scale = argc == 6 ? atoi(argv[5]) : 4;
        ret = scale >= 1 && scale <= 8 ? cmd_kit(&inv, argv[3], argv[4], scale) : usage();
    } else if(strcmp(cmd, "mock") == 0 && argc >= 5) {
        int scale = 4, max_images = 0, defect = 0, numbers = 0;
        bool args_ok = true;
        for(int i = 5; i < argc && args_ok; i++) {
            if(strcmp(argv[i], "--images") == 0 && i + 1 < argc) {
                max_images = atoi(argv[++i]);
                args_ok = max_images > 0;
            } else if(strcmp(argv[i], "--defect") == 0 && i + 1 < argc) {
                const char *name = argv[++i];
                defect = -1;
                for(int d = 1; d < MOCK_DEFECTS; d++) {
                    defect = strcmp(name, mock_defects[d]) == 0 ? d : defect;
                }
                args_ok = defect > 0;
            } else {
                scale = atoi(argv[i]);
                args_ok = numbers++ == 0 && scale >= 1 && scale <= 8;
            }
        }
        ret = args_ok ? cmd_mock(&inv, argv[3], argv[4], scale, max_images, defect) : usage();
    } else if(strcmp(cmd, "check-keys") == 0 && argc == 3) {
        ret = cmd_check_keys(&inv, argv[2]);
    } else if(strcmp(cmd, "validate") == 0 && argc >= 4 && argc <= 7) {
        const char *report_file = NULL;
        char asset[FRAME_KEY_FILE_SIZE] = "";
        bool args_ok = true;
        for(int i = 4; i < argc && args_ok; i++) {
            if(strcmp(argv[i], "--asset") == 0 && i + 1 < argc && asset[0] == '\0') {
                frame_key tmp;
                frame_key_set(&tmp, FRAME_SOURCE_BK, argv[++i], 0, 0, 0); // upper case, without extension
                path_printf(asset, sizeof(asset), "%s", tmp.file);
            } else if(report_file == NULL && argv[i][0] != '-') {
                report_file = argv[i];
            } else {
                args_ok = false;
            }
        }
        ret = args_ok ? cmd_validate(&inv, argv[3], report_file, asset[0] ? asset : NULL) : usage();
    } else {
        ret = usage();
    }
    hd_inventory_free(&inv);
    return ret;
}
