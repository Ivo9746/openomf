#include "inventory.h"
#include "formats/af.h"
#include "formats/bk.h"
#include "formats/error.h"
#include "formats/sprite.h"
#include "formats/vga_image.h"
#include "resources/af_move.h"
#include "resources/animation.h"
#include "utils/allocator.h"
#include "utils/list.h"
#include "utils/path.h"
#include "utils/str.h"
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TABLE_SIZE 256
#define TABLE_EMPTY -1
#define TABLE_NO_IMAGE -2

void path_printf(char *out, size_t size, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    const int n = vsnprintf(out, size, fmt, args);
    va_end(args);
    if(n < 0 || (size_t)n >= size) {
        fprintf(stderr, "hdtool: path too long (more than %zu characters): %s...\n", size - 1, out);
        exit(2);
    }
}

static bool scene_has_player_colors(const char *file);

static hd_frame *add_frame(hd_inventory *inv) {
    if(inv->count == inv->capacity) {
        inv->capacity = inv->capacity ? inv->capacity * 2 : 1024;
        inv->frames = omf_realloc(inv->frames, sizeof(hd_frame) * (size_t)inv->capacity);
    }
    hd_frame *f = &inv->frames[inv->count++];
    memset(f, 0, sizeof(*f));
    f->reference_of = -1;
    f->first = inv->count - 1;
    return f;
}

static void keep_buffer(hd_inventory *inv, uint8_t *buf) {
    inv->pixel_buffers = omf_realloc(inv->pixel_buffers, sizeof(uint8_t *) * (size_t)(inv->pixel_buffer_count + 1));
    inv->pixel_buffers[inv->pixel_buffer_count++] = buf;
}

static const vga_palette *keep_palette(hd_inventory *inv, const vga_palette *pal) {
    // Palettes are referenced by index later, so store them in a separate array that does not move.
    if(inv->palettes == NULL) {
        inv->palettes = omf_calloc(64, sizeof(vga_palette));
    }
    if(inv->palette_count >= 64) {
        return &inv->palettes[0];
    }
    inv->palettes[inv->palette_count] = *pal;
    return &inv->palettes[inv->palette_count++];
}

// Same steps as animation_create(): sprites in order, "missing" sprites show an earlier sprite of the same file.
static bool add_animation(hd_inventory *inv, frame_source source, const char *file, int anim_id, sd_animation *ani,
                          int *table, const vga_palette *palette) {
    for(int i = 0; i < sd_animation_get_sprite_count(ani); i++) {
        const sd_sprite *s = sd_animation_get_sprite(ani, i);
        if(s->missing) {
            int ref = table[s->index]; // index is a uint8_t: always within the table
            if(ref < 0) {
                continue; // refers to no image
            }
            const hd_frame target = inv->frames[ref];
            hd_frame *f = add_frame(inv);
            frame_key_set(&f->key, source, file, anim_id, i, target.key.fingerprint);
            f->w = target.w;
            f->h = target.h;
            f->pixels = target.pixels;
            f->ranges = target.ranges;
            f->palette = palette;
            f->pos_x = s->pos.x;
            f->pos_y = s->pos.y;
            f->reference_of = ref;
        } else if(s->width == 0 || s->height == 0) {
            if(s->index) {
                table[s->index] = TABLE_NO_IMAGE;
            }
            continue;
        } else {
            sd_vga_image raw;
            if(sd_sprite_vga_decode(&raw, s) != SD_SUCCESS) {
                fprintf(stderr, "hdtool: cannot decode %s anim %d sprite %d\n", file, anim_id, i);
                return false;
            }
            hd_frame *f = add_frame(inv);
            uint8_t *pixels = (uint8_t *)raw.data; // ownership moves to the inventory
            keep_buffer(inv, pixels);
            frame_key_set(&f->key, source, file, anim_id, i,
                          frame_fingerprint((int)raw.w, (int)raw.h, 0, pixels)); // sprites use 0 as transparent
            f->w = (int)raw.w;
            f->h = (int)raw.h;
            f->pixels = pixels;
            f->palette = palette;
            f->pos_x = s->pos.x;
            f->pos_y = s->pos.y;
            for(int p = 0; p < f->w * f->h; p++) {
                if(pixels[p] != 0) {
                    f->ranges |= (uint16_t)(1u << (pixels[p] / 16));
                }
            }
            if(s->index) {
                table[s->index] = inv->count - 1;
            }
        }
        hd_frame *f = &inv->frames[inv->count - 1];
        if(source == FRAME_SOURCE_AF && anim_id == ANIM_JUMPING) {
            f->pos_y -= JUMP_COORD_ADJUSTMENT; // as af_move_create() does after loading
        }
        f->player_colors =
            (f->ranges & 0x7) != 0 && (source == FRAME_SOURCE_AF || scene_has_player_colors(f->key.file));
        frame_key_path(&f->key, f->path, sizeof(f->path));
        frame_fingerprint_hex(f->key.fingerprint, f->fingerprint_hex);
    }
    return true;
}

static bool add_af(hd_inventory *inv, const char *resource_dir, const char *name, const vga_palette *palette) {
    char filename[1024];
    path_printf(filename, sizeof(filename), "%s/%s", resource_dir, name);
    path p;
    path_from_c(&p, filename);
    sd_af_file af;
    sd_af_create(&af);
    if(sd_af_load(&af, &p) != SD_SUCCESS) {
        fprintf(stderr, "hdtool: cannot load %s\n", filename);
        sd_af_free(&af);
        return false;
    }
    int table[TABLE_SIZE];
    for(int i = 0; i < TABLE_SIZE; i++) {
        table[i] = TABLE_EMPTY;
    }
    bool ok = true;
    for(int m = 0; m < MAX_AF_MOVES && ok; m++) {
        sd_move *move = sd_af_get_move(&af, m);
        if(move != NULL && move->animation != NULL) {
            ok = add_animation(inv, FRAME_SOURCE_AF, name, m, move->animation, table, palette);
        }
    }
    sd_af_free(&af);
    return ok;
}

static bool add_bk(hd_inventory *inv, const char *filename, const char *name, vga_palette *first_palette) {
    path p;
    path_from_c(&p, filename);
    sd_bk_file bk;
    sd_bk_create(&bk);
    if(sd_bk_load(&bk, &p) != SD_SUCCESS) {
        fprintf(stderr, "hdtool: cannot load %s\n", filename);
        sd_bk_free(&bk);
        return false;
    }
    vga_palette pal;
    memset(&pal, 0, sizeof(pal));
    if(bk.palette_count > 0) {
        pal = *sd_bk_get_palette(&bk, 0);
    }
    if(first_palette != NULL) {
        *first_palette = pal;
    }
    const vga_palette *palette = keep_palette(inv, &pal);
    int table[TABLE_SIZE];
    for(int i = 0; i < TABLE_SIZE; i++) {
        table[i] = TABLE_EMPTY;
    }
    bool ok = true;
    for(int a = 0; a < MAX_BK_ANIMS && ok; a++) {
        sd_bk_anim *anim = sd_bk_get_anim(&bk, a);
        if(anim != NULL && anim->animation != NULL) {
            ok = add_animation(inv, FRAME_SOURCE_BK, name, a, anim->animation, table, palette);
        }
    }
    sd_bk_free(&bk);
    return ok;
}

// Scenes that load the pilots' colours into palette indices 0-47 (palette_load_player_colors / _set_player_color)
static bool scene_has_player_colors(const char *file) {
    static const char *const scenes[] = {"ARENA0", "ARENA1", "ARENA2", "ARENA3", "ARENA4",
                                         "MECHLAB", "MELEE",  "NEWSROOM", "VS"};
    for(size_t i = 0; i < sizeof(scenes) / sizeof(scenes[0]); i++) {
        if(strcmp(file, scenes[i]) == 0) {
            return true;
        }
    }
    return false;
}

static int compare_names(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

static int compare_by_fingerprint(const void *a, const void *b, const hd_frame *frames) {
    const hd_frame *fa = &frames[*(const int *)a];
    const hd_frame *fb = &frames[*(const int *)b];
    if(fa->key.fingerprint != fb->key.fingerprint) {
        return fa->key.fingerprint < fb->key.fingerprint ? -1 : 1;
    }
    return *(const int *)a - *(const int *)b;
}

static const hd_frame *sort_frames; // qsort has no context argument in C11
static int compare_by_fingerprint_cb(const void *a, const void *b) {
    return compare_by_fingerprint(a, b, sort_frames);
}

// Group frames that show the same image: "first" points to the earliest of each group. Returns false if two
// different images have the same fingerprint (HD art is looked up by fingerprint, so that must never happen).
static bool group_images(hd_inventory *inv) {
    bool ok = true;
    int *order = omf_calloc((size_t)inv->count, sizeof(int));
    for(int i = 0; i < inv->count; i++) {
        order[i] = i;
    }
    sort_frames = inv->frames;
    qsort(order, (size_t)inv->count, sizeof(int), compare_by_fingerprint_cb);
    inv->images = 0;
    for(int i = 0; i < inv->count;) {
        int j = i;
        while(j < inv->count && inv->frames[order[j]].key.fingerprint == inv->frames[order[i]].key.fingerprint) {
            j++;
        }
        const int first = order[i]; // lowest index, thanks to the tie-break
        bool pilot = false, ordinary = false;
        for(int k = i; k < j; k++) {
            hd_frame *f = &inv->frames[order[k]];
            const hd_frame *a = &inv->frames[first];
            if(f->w != a->w || f->h != a->h || memcmp(f->pixels, a->pixels, (size_t)f->w * (size_t)f->h) != 0) {
                fprintf(stderr, "hdtool: %s and %s have the same fingerprint but different images\n", a->path,
                        f->path);
                ok = false;
            }
            f->first = first;
            pilot = pilot || f->player_colors;
            ordinary = ordinary || ((f->ranges & 0x7) != 0 && !f->player_colors);
        }
        inv->frames[first].colormask = pilot;
        inv->frames[first].mixed = pilot && ordinary;
        inv->mixed += pilot && ordinary;
        inv->frames[first].uses = j - i;
        inv->images++;
        i = j;
    }
    omf_free(order);
    return ok;
}

bool hd_inventory_load(hd_inventory *inv, const char *resource_dir) {
    memset(inv, 0, sizeof(*inv));
    snprintf(inv->resource_dir, sizeof(inv->resource_dir), "%s", resource_dir);

    // Scene files, sorted by name so the order does not depend on the file system
    path dir;
    path_from_c(&dir, resource_dir);
    list found;
    list_create(&found);
    path_glob(&dir, &found, "*.bk");
    char(*names)[64] = omf_calloc(list_size(&found) + 1, 64);
    int name_count = 0;
    iterator it;
    path *pp;
    list_iter_begin(&found, &it);
    foreach(it, pp) {
        str fn;
        path_filename(pp, &fn);
        if(str_size(&fn) < 63 && str_size(&fn) > 3) {
            path_printf(names[name_count], 64, "%s", str_c(&fn));
            for(char *c = names[name_count]; *c; c++) {
                *c = (char)toupper((unsigned char)*c);
            }
            if(strcmp(names[name_count], "OPENOMF.BK") != 0) { // OpenOMF's own logo scene, not original art
                name_count++;
            }
        }
        str_free(&fn);
    }
    list_free(&found);
    qsort(names, (size_t)name_count, 64, compare_names);

    // HARs have no palette of their own: previews use arena 0's first palette, like the first fight
    vga_palette arena_palette;
    memset(&arena_palette, 0, sizeof(arena_palette));
    bool ok = true;
    char filename[1024];
    for(int i = 0; i < name_count && ok; i++) {
        path_printf(filename, sizeof(filename), "%s/%s", resource_dir, names[i]);
        ok = add_bk(inv, filename, names[i], strcmp(names[i], "ARENA0.BK") == 0 ? &arena_palette : NULL);
    }
    const vga_palette *har_palette = keep_palette(inv, &arena_palette);
    for(int fighter = 0; fighter <= 10 && ok; fighter++) {
        char name[32];
        path_printf(name, sizeof(name), "FIGHTR%d.AF", fighter);
        ok = add_af(inv, resource_dir, name, har_palette);
    }
    omf_free(names);
    if(ok) {
        ok = group_images(inv);
    }
    return ok && inv->count > 0;
}

void hd_inventory_free(hd_inventory *inv) {
    for(int i = 0; i < inv->pixel_buffer_count; i++) {
        omf_free(inv->pixel_buffers[i]);
    }
    omf_free(inv->pixel_buffers);
    omf_free(inv->frames);
    omf_free(inv->palettes);
    memset(inv, 0, sizeof(*inv));
}

int hd_inventory_find_path(const hd_inventory *inv, const char *path) {
    for(int i = 0; i < inv->count; i++) {
        if(strcmp(inv->frames[i].path, path) == 0) {
            return i;
        }
    }
    return -1;
}
