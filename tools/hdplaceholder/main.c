/*
 * hdplaceholder: build a placeholder "HD" sprite pack, used by the regression tests.
 *
 *   hdplaceholder <resource dir> <pack.zip> [scale]
 *
 * Writes a mod (manifest.ini plus one PNG per frame) that replaces every sprite of every HAR (FIGHTR0-10.AF)
 * and every arena (ARENA0-4.BK) with a copy scaled up `scale` times (default 4), framed by an opaque border so the
 * replacement is visible and its silhouette differs from the original. The PNGs use the plain `<frame>.png` names,
 * so the game loads them at any window size.
 *
 * Replacement art must never change gameplay: with this pack loaded, the REC tests must still produce the golden
 * state traces.
 */
#include "formats/af.h"
#include "formats/bk.h"
#include "formats/error.h"
#include "formats/sprite.h"
#include "formats/vga_image.h"
#include "utils/compat.h"
#include "utils/path.h"
#include "utils/png_writer.h"
#include "zip.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BORDER_INDEX 255

// snprintf() for file names and paths: exits with an error instead of going on with a cut-off name.
static void path_printf(char *out, size_t size, const char *fmt, ...) ATTR_FORMAT_PRINTF(3, 4);

static void path_printf(char *out, size_t size, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(out, size, fmt, args);
    va_end(args);
    if(n < 0 || (size_t)n >= size) {
        fprintf(stderr, "hdplaceholder: path too long (more than %zu characters): %s...\n", size - 1, out);
        exit(2);
    }
}

typedef struct pack_writer {
    struct zip_t *zip;
    const char *tmp_png;
    const vga_palette *palette;
    int scale;
    unsigned frames;
} pack_writer;

// Scale up nearest-neighbour and draw an opaque border of one original pixel's width.
static bool write_frame(pack_writer *pw, const char *entry_name, const sd_sprite *sprite) {
    if(sprite->missing || sprite->width == 0 || sprite->height == 0 || sprite->len == 0) {
        return true; // nothing of its own to replace
    }
    sd_vga_image original;
    if(sd_sprite_vga_decode(&original, sprite) != SD_SUCCESS) {
        fprintf(stderr, "hdplaceholder: cannot decode %s\n", entry_name);
        return false;
    }
    const int s = pw->scale;
    const int w = original.w * s;
    const int h = original.h * s;
    unsigned char *big = malloc((size_t)w * (size_t)h);
    if(big == NULL) {
        sd_vga_image_free(&original);
        return false;
    }
    for(int y = 0; y < h; y++) {
        for(int x = 0; x < w; x++) {
            bool border = x < s || y < s || x >= w - s || y >= h - s;
            big[y * w + x] = border ? BORDER_INDEX : (unsigned char)original.data[(y / s) * original.w + (x / s)];
        }
    }
    sd_vga_image_free(&original);

    path tmp;
    path_from_c(&tmp, pw->tmp_png);
    bool ok = write_paletted_png(&tmp, w, h, pw->palette, big);
    free(big);
    if(ok) {
        ok = zip_entry_open(pw->zip, entry_name) == 0 && zip_entry_fwrite(pw->zip, pw->tmp_png) == 0;
        zip_entry_close(pw->zip);
    }
    if(!ok) {
        fprintf(stderr, "hdplaceholder: cannot write %s\n", entry_name);
        return false;
    }
    pw->frames++;
    return true;
}

static bool write_animation(pack_writer *pw, const char *prefix, int anim_id, const sd_animation *ani) {
    char entry_name[256];
    for(int frame = 0; frame < sd_animation_get_sprite_count(ani); frame++) {
        path_printf(entry_name, sizeof(entry_name), "%s/%d/%d.png", prefix, anim_id, frame);
        if(!write_frame(pw, entry_name, sd_animation_get_sprite((sd_animation *)ani, frame))) {
            return false;
        }
    }
    return true;
}

static bool write_fighter(pack_writer *pw, const char *resource_dir, int fighter) {
    char filename[1024];
    char prefix[64];
    path_printf(filename, sizeof(filename), "%s/FIGHTR%d.AF", resource_dir, fighter);
    path_printf(prefix, sizeof(prefix), "fighters/fightr%d", fighter);
    path p;
    path_from_c(&p, filename);
    sd_af_file af;
    sd_af_create(&af);
    if(sd_af_load(&af, &p) != SD_SUCCESS) {
        fprintf(stderr, "hdplaceholder: cannot load %s\n", filename);
        sd_af_free(&af);
        return false;
    }
    bool ok = true;
    for(int i = 0; i < MAX_AF_MOVES && ok; i++) {
        sd_move *move = sd_af_get_move(&af, i);
        if(move != NULL && move->animation != NULL) {
            ok = write_animation(pw, prefix, i, move->animation);
        }
    }
    sd_af_free(&af);
    return ok;
}

static bool write_arena(pack_writer *pw, const sd_bk_file *bk, int arena) {
    char prefix[64];
    path_printf(prefix, sizeof(prefix), "scenes/arena%d", arena);
    for(int i = 0; i < MAX_BK_ANIMS; i++) {
        sd_bk_anim *anim = sd_bk_get_anim(bk, i);
        if(anim != NULL && anim->animation != NULL && !write_animation(pw, prefix, i, anim->animation)) {
            return false;
        }
    }
    return true;
}

int main(int argc, char *argv[]) {
    if(argc < 3 || argc > 4) {
        fprintf(stderr, "usage: hdplaceholder <resource dir> <pack.zip> [scale]\n");
        return 2;
    }
    const char *resource_dir = argv[1];
    const char *zip_name = argv[2];
    int scale = argc == 4 ? atoi(argv[3]) : 4;
    if(scale < 1 || scale > 8) {
        fprintf(stderr, "hdplaceholder: scale must be 1-8\n");
        return 2;
    }

    char tmp_png[1100];
    path_printf(tmp_png, sizeof(tmp_png), "%s.tmp.png", zip_name);
    struct zip_t *zip = zip_open(zip_name, ZIP_DEFAULT_COMPRESSION_LEVEL, 'w');
    if(zip == NULL) {
        fprintf(stderr, "hdplaceholder: cannot create %s\n", zip_name);
        return 2;
    }
    static const char manifest[] = "name = \"hd-placeholder\"\n"
                                   "mod_api = \"1.0\"\n"
                                   "version = \"1.0.0\"\n";
    zip_entry_open(zip, "manifest.ini");
    zip_entry_write(zip, manifest, sizeof(manifest) - 1);
    zip_entry_close(zip);

    pack_writer pw = {zip, tmp_png, NULL, scale, 0};
    bool ok = true;
    for(int arena = 0; arena < 5 && ok; arena++) {
        char filename[1024];
        path_printf(filename, sizeof(filename), "%s/ARENA%d.BK", resource_dir, arena);
        path p;
        path_from_c(&p, filename);
        sd_bk_file bk;
        sd_bk_create(&bk);
        if(sd_bk_load(&bk, &p) != SD_SUCCESS) {
            fprintf(stderr, "hdplaceholder: cannot load %s\n", filename);
            ok = false;
        } else {
            pw.palette = sd_bk_get_palette(&bk, 0); // only for viewing the PNGs; the game uses the indices
            ok = write_arena(&pw, &bk, arena);
            if(ok && arena == 0) {
                // The fighters have no palette of their own: show them with the first arena's.
                for(int fighter = 0; fighter <= 10 && ok; fighter++) {
                    ok = write_fighter(&pw, resource_dir, fighter);
                }
            }
        }
        sd_bk_free(&bk);
    }
    zip_close(zip);
    remove(tmp_png);
    if(!ok) {
        remove(zip_name);
        return 1;
    }
    printf("hdplaceholder: wrote %u frames at %dx to %s\n", pw.frames, scale, zip_name);
    return 0;
}
