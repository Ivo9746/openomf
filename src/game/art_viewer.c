#include "game/art_viewer.h"
#include "formats/palette.h"
#include "formats/script.h"
#include "game/presentation/hud_fx.h"
#include "resources/af.h"
#include "resources/af_loader.h"
#include "resources/bk.h"
#include "resources/bk_loader.h"
#include "resources/frame_key.h"
#include "resources/hd_art_check.h"
#include "resources/ids.h"
#include "resources/resource_files.h"
#include "resources/sprite.h"
#include "utils/allocator.h"
#include "utils/log.h"
#include "utils/png_reader.h"
#include "utils/png_writer.h"
#include "utils/vector.h"
#include "video/enums.h"
#include "video/hd_pack.h"
#include "video/vga_state.h"
#include "video/video.h"
#include <SDL.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_ANIMS 256
#define HAR_FLOOR 178.0f     // where a HAR's anchor is drawn
#define SPLIT_LEFT 90.0f     // split view: the original's anchor
#define SPLIT_RIGHT 230.0f   // and the HD art's
#define TEXT_CELL 4.0f       // letters of the viewer, in 320x200 units
#define OUTLINE_WIDTH 0.25f  // the original's outline, in original pixels
#define PLAY_MS_PER_TICK 10u // playback: one game tick every 10 ms

typedef enum view_mode
{
    VIEW_SPLIT,
    VIEW_HD,
    VIEW_CLASSIC,
    VIEW_COUNT
} view_mode;

enum
{
    MARK_OUTLINE = 1,
    MARK_ANCHOR = 2,
    MARK_HITS = 4,
    MARK_DIFF = 8,
};

typedef enum light_mode
{
    LIGHT_OFF,
    LIGHT_ON,    // the arena light: ambient and a key light that shapes normal maps
    LIGHT_POINT, // and a point light that follows the mouse
    LIGHT_COUNT
} light_mode;

// Pilot colours to try the colormasks with: altpal colours of the primary, secondary and tertiary block. 0: the
// colours of the palette as loaded.
#define PILOT_PRESETS 6
static const int pilot_presets[PILOT_PRESETS][3] = {
    {-1, -1, -1},
    {0,  8,  4 },
    {3,  14, 11},
    {6,  1,  13},
    {10, 5,  15},
    {12, 7,  2 }
};

// What the art of the frame shown looks like against its original (art_dir)
typedef struct art_check {
    bool done;     // checked for the frame shown
    bool found;    // the source pack has art for it
    bool readable; // and it has the expected size
    int art_w, art_h;
    hd_art_geometry geometry;
    double silhouette;
    hd_art_anchor anchor;
    bool *coverage; // per original pixel
} art_check;

typedef struct viewer {
    char file[FRAME_KEY_FILE_SIZE];
    bool is_har;
    af af_data;
    bk bk_data;
    bool af_loaded, bk_loaded;
    surface backdrop; // black: the renderer does not clear the frame before, the game's backgrounds cover it
    animation *anims[MAX_ANIMS];
    int anim_ids[MAX_ANIMS];
    int anim_count;
    int anim;  // index into anims
    int frame; // sprite index in the animation
    bool playing;
    unsigned play_ms;
    script play_script;
    bool script_ok;
    view_mode mode;
    unsigned marks;
    int pilot;
    light_mode light;
    float light_x, light_y;
    hd_pack *pack; // the compiled pack the renderer uses, to say whether a frame has HD art
    const path *art_dir;
    art_check check;
} viewer;

// The viewer's marks and texts
static video_hud overlay;
// One screen pixel in 320x200 units: marks are never thinner, or they could fall between pixels
static float screen_pixel = 0.34f;

// ---------------------------------------------------------------------------------------------------------------
// Loading

static bool find_resource(const char *name, int *id) {
    frame_key want;
    frame_key_set(&want, FRAME_SOURCE_BK, name, 0, 0, 0); // upper case, without extension
    for(int i = 0; i < NUMBER_OF_RESOURCES; i++) {
        const char *file = get_resource_file((unsigned)i);
        const char *dot = file != NULL ? strrchr(file, '.') : NULL;
        if(dot == NULL || (!is_har((unsigned)i) && SDL_strcasecmp(dot, ".BK") != 0)) {
            continue;
        }
        frame_key k;
        frame_key_set(&k, FRAME_SOURCE_BK, file, 0, 0, 0);
        if(strcmp(k.file, want.file) == 0) {
            *id = i;
            return true;
        }
    }
    return false;
}

static bool load_bk(bk *b, int id) {
    const path filename = get_resource_filename(get_resource_file((unsigned)id));
    return load_bk_file(b, &filename) == 0;
}

static bool viewer_load(viewer *v, const char *name) {
    int id;
    if(!find_resource(name, &id)) {
        log_error("Viewer: %s is not a HAR or scene file of the game", name);
        return false;
    }
    frame_key k;
    frame_key_set(&k, FRAME_SOURCE_BK, get_resource_file((unsigned)id), 0, 0, 0);
    snprintf(v->file, sizeof(v->file), "%s", k.file);
    v->is_har = is_har((unsigned)id) != 0;
    if(v->is_har) {
        if(load_af_file(&v->af_data, id) != 0) {
            log_error("Viewer: cannot load %s", v->file);
            return false;
        }
        v->af_loaded = true;
        for(int i = 0; i < MAX_ANIMS && v->anim_count < MAX_ANIMS; i++) {
            af_move *move = af_get_move(&v->af_data, i);
            if(move != NULL && animation_get_sprite_count(&move->ani) > 0) {
                v->anim_ids[v->anim_count] = i;
                v->anims[v->anim_count++] = &move->ani;
            }
        }
        // HARs are drawn in the arena's palette
        if(!load_bk(&v->bk_data, BK_ARENA0)) {
            log_error("Viewer: cannot load the arena palette");
            return false;
        }
        v->bk_loaded = true;
    } else {
        if(!load_bk(&v->bk_data, id)) {
            log_error("Viewer: cannot load %s", v->file);
            return false;
        }
        v->bk_loaded = true;
        for(int i = 0; i < MAX_ANIMS && v->anim_count < MAX_ANIMS; i++) {
            bk_info *info = bk_get_info(&v->bk_data, i);
            if(info != NULL && animation_get_sprite_count(&info->ani) > 0) {
                v->anim_ids[v->anim_count] = i;
                v->anims[v->anim_count++] = &info->ani;
            }
        }
    }
    if(v->anim_count == 0) {
        log_error("Viewer: %s has no animations", v->file);
        return false;
    }
    return true;
}

static void viewer_free(viewer *v) {
    if(v->script_ok) {
        script_free(&v->play_script);
    }
    omf_free(v->check.coverage);
    hd_pack_close(&v->pack);
    if(v->af_loaded) {
        af_free(&v->af_data);
    }
    if(v->bk_loaded) {
        bk_free(&v->bk_data);
    }
    surface_free(&v->backdrop);
}

static void apply_palette(const viewer *v) {
    vga_palette *pal = bk_get_palette((bk *)&v->bk_data, 0);
    if(pal != NULL) {
        vga_state_set_base_palette_from(pal);
    }
    if(!v->is_har || pilot_presets[v->pilot][0] < 0) {
        return;
    }
    for(int block = 0; block < 3; block++) {
        vga_palette colors;
        vga_palette_init(&colors);
        palette_load_altpal_player_color(&colors, 0, pilot_presets[v->pilot][block], block);
        vga_state_set_base_palette_from_range(&colors, block * 16, block * 16, 16);
    }
}

static animation *current_anim(const viewer *v) {
    return v->anims[v->anim];
}

static const sprite *current_sprite(const viewer *v) {
    return animation_get_sprite(current_anim(v), v->frame);
}

static void select_anim(viewer *v, int anim) {
    v->anim = (anim % v->anim_count + v->anim_count) % v->anim_count;
    v->frame = 0;
    v->play_ms = 0;
    if(v->script_ok) {
        script_free(&v->play_script);
        v->script_ok = false;
    }
    script_create(&v->play_script);
    int invalid = 0;
    v->script_ok = script_decode_str(&v->play_script, &current_anim(v)->animation_string, &invalid) == 0 &&
                   script_get_total_ticks(&v->play_script) > 0;
    if(!v->script_ok) {
        script_free(&v->play_script);
    }
    v->check.done = false;
}

static void select_frame(viewer *v, int frame) {
    const int count = animation_get_sprite_count(current_anim(v));
    v->frame = (frame % count + count) % count;
    v->check.done = false;
}

// ---------------------------------------------------------------------------------------------------------------
// Checks against the source pack (art_dir)

// "key = value" lines of a small ini file: the value of key, or fallback
static int ini_int(const char *file, const char *key, int fallback) {
    FILE *in = fopen(file, "rb");
    if(in == NULL) {
        return fallback;
    }
    char line[256];
    int value = fallback;
    const size_t key_len = strlen(key);
    while(fgets(line, sizeof(line), in) != NULL) {
        const char *p = line;
        while(*p == ' ' || *p == '\t') {
            p++;
        }
        if(strncmp(p, key, key_len) != 0) {
            continue;
        }
        p += key_len;
        while(*p == ' ' || *p == '\t') {
            p++;
        }
        if(*p == '=') {
            value = atoi(p + 1);
        }
    }
    fclose(in);
    return value;
}

static void check_art(viewer *v) {
    art_check *c = &v->check;
    if(c->done) {
        return;
    }
    omf_free(c->coverage);
    memset(c, 0, sizeof(*c));
    c->done = true;
    if(v->art_dir == NULL || !path_is_set(v->art_dir)) {
        return;
    }
    const sprite *sp = current_sprite(v);
    const surface *sur = sprite_get_collision_surface(sp);
    if(sur == NULL) {
        return;
    }
    // By fingerprint first, then by path key, as hdtool
    char hex[FRAME_FINGERPRINT_HEX_SIZE], key_path[FRAME_KEY_PATH_SIZE], base[1024], file[1100];
    frame_fingerprint_hex(sprite_original_fingerprint(sp), hex);
    frame_key_path(&sp->key, key_path, sizeof(key_path));
    snprintf(base, sizeof(base), "%s/by-fingerprint/%s", path_c(v->art_dir), hex);
    snprintf(file, sizeof(file), "%s.png", base);
    FILE *probe = fopen(file, "rb");
    if(probe == NULL) {
        snprintf(base, sizeof(base), "%s/%s", path_c(v->art_dir), key_path);
        snprintf(file, sizeof(file), "%s.png", base);
        probe = fopen(file, "rb");
    }
    if(probe == NULL) {
        return;
    }
    fclose(probe);
    c->found = true;
    char ini[1100];
    snprintf(ini, sizeof(ini), "%s/pack.ini", path_c(v->art_dir));
    hd_art_geometry *g = &c->geometry;
    g->w = sur->w;
    g->h = sur->h;
    g->scale = ini_int(ini, "scale", 1);
    snprintf(ini, sizeof(ini), "%s.ini", base);
    g->scale = ini_int(ini, "scale", g->scale);
    static const char *const bleed_keys[4] = {"bleed_left", "bleed_top", "bleed_right", "bleed_bottom"};
    for(int i = 0; i < 4; i++) {
        g->bleed[i] = ini_int(ini, bleed_keys[i], 0);
    }
    path art_file;
    path_from_c(&art_file, file);
    unsigned char *rgba = read_rgba_png(&art_file, &c->art_w, &c->art_h);
    if(rgba == NULL || g->scale < 1 || c->art_w != hd_art_width(g) || c->art_h != hd_art_height(g)) {
        omf_free(rgba);
        return;
    }
    c->readable = true;
    uint8_t *pixels = omf_calloc((size_t)sur->w * (size_t)sur->h, 1);
    for(int i = 0; i < sur->w * sur->h; i++) {
        pixels[i] = sur->data[i] == sur->transparent ? 0 : (uint8_t)(sur->data[i] == 0 ? 1 : sur->data[i]);
    }
    c->silhouette = hd_art_silhouette_difference(g, pixels, rgba);
    hd_art_find_anchor(g, pixels, rgba, &c->anchor);
    c->coverage = omf_calloc((size_t)sur->w * (size_t)sur->h, sizeof(bool));
    hd_art_coverage(g, rgba, c->coverage);
    omf_free(pixels);
    omf_free(rgba);
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing

static void mark(float x, float y, float w, float h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if(overlay.count >= VIDEO_HUD_MAX_ITEMS || w <= 0.0f || h <= 0.0f) {
        return;
    }
    if(w < screen_pixel) {
        x -= (screen_pixel - w) * 0.5f;
        w = screen_pixel;
    }
    if(h < screen_pixel) {
        y -= (screen_pixel - h) * 0.5f;
        h = screen_pixel;
    }
    video_hud_item *item = &overlay.items[overlay.count++];
    memset(item, 0, sizeof(*item));
    item->x = x;
    item->y = y;
    item->w = w;
    item->h = h;
    item->alpha = 1.0f;
    item->kind = VIDEO_HUD_RECT;
    item->color = VIDEO_HUD_CUSTOM;
    item->anchor = VIDEO_ANCHOR_CENTER;
    item->rgba[0] = r;
    item->rgba[1] = g;
    item->rgba[2] = b;
    item->rgba[3] = a;
}

static void write_text(float x, float y, const char *text) {
    const video_hud_font *font = overlay.font;
    for(const char *ch = text; *ch != 0 && overlay.count < VIDEO_HUD_MAX_ITEMS; ch++, x += TEXT_CELL) {
        const int glyph = toupper((unsigned char)*ch) - VIDEO_HUD_FIRST_GLYPH;
        if(font == NULL || glyph <= 0 || glyph >= font->count) {
            continue;
        }
        video_hud_item *item = &overlay.items[overlay.count++];
        memset(item, 0, sizeof(*item));
        item->x = x;
        item->y = y;
        item->w = TEXT_CELL;
        item->h = TEXT_CELL;
        item->alpha = 1.0f;
        item->kind = VIDEO_HUD_GLYPH;
        item->color = VIDEO_HUD_CUSTOM;
        item->anchor = VIDEO_ANCHOR_CENTER;
        item->glyph = (uint8_t)glyph;
        item->rgba[0] = item->rgba[1] = item->rgba[2] = item->rgba[3] = 255;
    }
}

static bool opaque_at(const surface *sur, int x, int y) {
    return x >= 0 && y >= 0 && x < sur->w && y < sur->h && sur->data[y * sur->w + x] != sur->transparent;
}

// The original's outline: lines a quarter pixel wide on the inside of its edge, joined into runs
static void mark_outline(const surface *sur, float ox, float oy) {
    const float t = OUTLINE_WIDTH;
    for(int y = 0; y < sur->h; y++) {
        for(int side = 0; side < 2; side++) {
            const int ny = side == 0 ? y - 1 : y + 1;
            for(int x = 0; x < sur->w;) {
                if(!opaque_at(sur, x, y) || opaque_at(sur, x, ny)) {
                    x++;
                    continue;
                }
                int end = x;
                while(end < sur->w && opaque_at(sur, end, y) && !opaque_at(sur, end, ny)) {
                    end++;
                }
                mark(ox + x, oy + y + (side == 0 ? 0.0f : 1.0f - t), (float)(end - x), t, 0, 230, 255, 230);
                x = end;
            }
        }
    }
    for(int x = 0; x < sur->w; x++) {
        for(int side = 0; side < 2; side++) {
            const int nx = side == 0 ? x - 1 : x + 1;
            for(int y = 0; y < sur->h;) {
                if(!opaque_at(sur, x, y) || opaque_at(sur, nx, y)) {
                    y++;
                    continue;
                }
                int end = y;
                while(end < sur->h && opaque_at(sur, x, end) && !opaque_at(sur, nx, end)) {
                    end++;
                }
                mark(ox + x + (side == 0 ? 0.0f : 1.0f - t), oy + y, t, (float)(end - y), 0, 230, 255, 230);
                y = end;
            }
        }
    }
}

// Where the art's silhouette differs: red where it leaves the original uncovered, yellow where it covers more
static void mark_difference(const viewer *v, const surface *sur, float ox, float oy) {
    const art_check *c = &v->check;
    if(!c->readable || c->coverage == NULL) {
        return;
    }
    for(int y = 0; y < sur->h; y++) {
        for(int x = 0; x < sur->w;) {
            const bool orig = opaque_at(sur, x, y);
            const bool art = c->coverage[y * sur->w + x];
            if(orig == art) {
                x++;
                continue;
            }
            int end = x;
            while(end < sur->w && opaque_at(sur, end, y) == orig && c->coverage[y * sur->w + end] == art) {
                end++;
            }
            if(orig) {
                mark(ox + x, oy + y, (float)(end - x), 1.0f, 255, 40, 40, 140);
            } else {
                mark(ox + x, oy + y, (float)(end - x), 1.0f, 255, 220, 0, 120);
            }
            x = end;
        }
    }
}

static void mark_anchor(float ax, float ay) {
    mark(ax - 4.0f, ay - 0.15f, 8.0f, 0.3f, 255, 50, 50, 255);
    mark(ax - 0.15f, ay - 4.0f, 0.3f, 8.0f, 255, 50, 50, 255);
}

static void mark_hits(const viewer *v, float ax, float ay) {
    const animation *ani = current_anim(v);
    for(unsigned i = 0; i < vector_size(&ani->collision_coords); i++) {
        const collision_coord *cc = vector_get(&ani->collision_coords, i);
        if(cc->frame_index == current_sprite(v)->id || cc->frame_index == v->frame) {
            mark(ax + cc->pos.x - 0.75f, ay + cc->pos.y - 0.75f, 1.5f, 1.5f, 255, 240, 0, 230);
        }
    }
}

// One view of the frame: the sprite with its anchor at (ax, ay), and the marks asked for
static void draw_view(const viewer *v, float ax, float ay, bool hd) {
    const sprite *sp = current_sprite(v);
    const surface *sur = sprite_get_collision_surface(sp);
    if(sur == NULL) {
        return;
    }
    const float ox = ax + (float)sp->pos.x, oy = ay + (float)sp->pos.y;
    video_set_anchor(VIDEO_ANCHOR_PLAYFIELD);
    video_draw_full(sur, (int)ox, (int)oy, sur->w, sur->h, 0, 0, 0, 255, 255, 0, hd ? 0 : SPRITE_NO_HD);
    if((v->marks & MARK_DIFF) && hd) {
        mark_difference(v, sur, ox, oy);
    }
    if(v->marks & MARK_OUTLINE) {
        mark_outline(sur, ox, oy);
    }
    if(v->marks & MARK_HITS) {
        mark_hits(v, ax, ay);
    }
    if(v->marks & MARK_ANCHOR) {
        mark_anchor(ax, ay);
    }
}

static void set_lighting(const viewer *v) {
    if(v->light == LIGHT_OFF || !video_has_lighting()) {
        return;
    }
    static video_lighting l;
    memset(&l, 0, sizeof(l));
    l.lit = true;
    for(int i = 0; i < 3; i++) {
        l.ambient_top[i] = 0.8f;
        l.ambient_bottom[i] = 0.7f;
    }
    const float kx = -0.45f, ky = -0.55f, kz = 0.7f;
    const float len = sqrtf(kx * kx + ky * ky + kz * kz);
    l.key_dir[0] = kx / len;
    l.key_dir[1] = ky / len;
    l.key_dir[2] = kz / len;
    l.key_strength = 0.9f;
    l.emissive = 1.5f;
    if(v->light == LIGHT_POINT) {
        video_light *p = &l.lights[l.light_count++];
        p->x = v->light_x;
        p->y = v->light_y;
        p->radius = 140.0f;
        p->height = 35.0f;
        p->r = 1.2f;
        p->g = 1.0f;
        p->b = 0.8f;
    }
    video_set_lighting(&l);
}

static const char *mode_name(view_mode mode) {
    return mode == VIEW_SPLIT ? "SPLIT" : (mode == VIEW_HD ? "HD" : "ORIGINAL");
}

static void draw_texts(viewer *v) {
    const sprite *sp = current_sprite(v);
    char line[256], key_path[FRAME_KEY_PATH_SIZE], hex[FRAME_FINGERPRINT_HEX_SIZE];
    frame_key_path(&sp->key, key_path, sizeof(key_path));
    const uint64_t fingerprint = sprite_original_fingerprint(sp);
    frame_fingerprint_hex(fingerprint, hex);
    snprintf(line, sizeof(line), "%s  %s %d  SPRITE %d OF %d%s   VIEW %s", v->file, v->is_har ? "MOVE" : "ANIM",
             v->anim_ids[v->anim], v->frame, animation_get_sprite_count(current_anim(v)), v->playing ? "  PLAYING" : "",
             mode_name(v->mode));
    write_text(2.0f, 2.0f, line);
    snprintf(line, sizeof(line), "%s  %s  HD ART %s", key_path, hex,
             v->pack != NULL && hd_pack_find(v->pack, fingerprint) != NULL ? "YES" : "NO");
    write_text(2.0f, 7.0f, line);
    if(v->art_dir != NULL && path_is_set(v->art_dir)) {
        const art_check *c = &v->check;
        if(!c->found) {
            snprintf(line, sizeof(line), "SOURCE ART: NONE");
        } else if(!c->readable) {
            snprintf(line, sizeof(line), "SOURCE ART: %dX%d, EXPECTED %dX%d", c->art_w, c->art_h,
                     hd_art_width(&c->geometry), hd_art_height(&c->geometry));
        } else if(c->anchor.clear) {
            snprintf(line, sizeof(line), "SOURCE ART: SILHOUETTE %.0f%%, ANCHOR OFF BY %+.1f, %+.1f PIXELS",
                     c->silhouette * 100.0, c->anchor.dx2 / 2.0, c->anchor.dy2 / 2.0);
        } else {
            snprintf(line, sizeof(line), "SOURCE ART: SILHOUETTE %.0f%%, ANCHOR OK", c->silhouette * 100.0);
        }
        write_text(2.0f, 12.0f, line);
    }
    if(v->mode == VIEW_SPLIT && v->is_har) {
        write_text(SPLIT_LEFT - 16.0f, 30.0f, "ORIGINAL");
        write_text(SPLIT_RIGHT - 4.0f, 30.0f, "HD");
    }
    write_text(2.0f, 189.0f, "LEFT RIGHT SPRITE  UP DOWN MOVE  SPACE PLAY  TAB VIEW  P PILOT  L LIGHT");
    snprintf(line, sizeof(line), "MARKS: O OUTLINE%s  A ANCHOR%s  H HITS%s  D DIFF%s  R RELOAD  ESC QUIT",
             v->marks & MARK_OUTLINE ? "*" : "", v->marks & MARK_ANCHOR ? "*" : "", v->marks & MARK_HITS ? "*" : "",
             v->marks & MARK_DIFF ? "*" : "");
    write_text(2.0f, 194.0f, line);
}

// The game's view in the window: 4:3 in the middle
static bool game_view(float *x, float *y, float *w, float *h) {
    int ww = 0, wh = 0, aspect = 0, fb_scale = 1;
    bool fs = false, vsync = false;
    video_get_state(&ww, &wh, &fs, &vsync, &aspect, &fb_scale);
    if(ww <= 0 || wh <= 0) {
        return false;
    }
    *w = (float)wh * 4.0f / 3.0f < (float)ww ? (float)wh * 4.0f / 3.0f : (float)ww;
    *h = *w * 3.0f / 4.0f;
    *x = ((float)ww - *w) * 0.5f;
    *y = ((float)wh - *h) * 0.5f;
    return true;
}

static void render(viewer *v) {
    float vx, vy, vw, vh;
    if(game_view(&vx, &vy, &vw, &vh)) {
        screen_pixel = 200.0f / vh;
    }
    check_art(v);
    apply_palette(v);
    vga_state_render();
    video_render_prepare(0);
    overlay.count = 0;
    overlay.font = hud_fx_font();
    video_draw_background(&v->backdrop);
    if(!v->is_har) {
        // Scene sprites at the animation's start position, as the scene puts them
        const vec2i start = current_anim(v)->start_pos;
        if(v->mode == VIEW_SPLIT) {
            draw_view(v, (float)start.x - 80.0f, (float)start.y, false);
            draw_view(v, (float)start.x + 80.0f, (float)start.y, true);
        } else {
            draw_view(v, (float)start.x, (float)start.y, v->mode == VIEW_HD);
        }
    } else if(v->mode == VIEW_SPLIT) {
        draw_view(v, SPLIT_LEFT, HAR_FLOOR, false);
        draw_view(v, SPLIT_RIGHT, HAR_FLOOR, true);
    } else {
        draw_view(v, 160.0f, HAR_FLOOR, v->mode == VIEW_HD);
    }
    set_lighting(v);
    draw_texts(v);
    video_draw_hud(&overlay);
}

// ---------------------------------------------------------------------------------------------------------------
// Input and the main loop

static void reload(viewer *v) {
    video_reinit_renderer();
    hd_pack_close(&v->pack);
    if(hd_pack_configured_enabled() && *hd_pack_configured_dir() != 0) {
        v->pack = hd_pack_open(hd_pack_configured_dir());
    }
    v->check.done = false;
    log_info("Viewer: HD pack and source art read again");
}

static void advance_playback(viewer *v, unsigned ms) {
    if(!v->playing || !v->script_ok) {
        return;
    }
    v->play_ms += ms;
    const unsigned total = script_get_total_ticks(&v->play_script);
    const script_frame *f = script_get_frame_at(&v->play_script, (int)((v->play_ms / PLAY_MS_PER_TICK) % total));
    if(f != NULL && f->sprite != v->frame && f->sprite >= 0 &&
       f->sprite < animation_get_sprite_count(current_anim(v))) {
        v->frame = f->sprite;
        v->check.done = false;
    }
}

static void handle_key(viewer *v, SDL_Keycode key) {
    switch(key) {
        case SDLK_LEFT:
            v->playing = false;
            select_frame(v, v->frame - 1);
            break;
        case SDLK_RIGHT:
            v->playing = false;
            select_frame(v, v->frame + 1);
            break;
        case SDLK_UP:
            v->playing = false;
            select_anim(v, v->anim - 1);
            break;
        case SDLK_DOWN:
            v->playing = false;
            select_anim(v, v->anim + 1);
            break;
        case SDLK_SPACE:
            v->playing = !v->playing && v->script_ok;
            v->play_ms = 0;
            break;
        case SDLK_TAB:
            v->mode = (view_mode)((v->mode + 1) % VIEW_COUNT);
            break;
        case SDLK_o:
            v->marks ^= MARK_OUTLINE;
            break;
        case SDLK_a:
            v->marks ^= MARK_ANCHOR;
            break;
        case SDLK_h:
            v->marks ^= MARK_HITS;
            break;
        case SDLK_d:
            v->marks ^= MARK_DIFF;
            break;
        case SDLK_p:
            v->pilot = (v->pilot + 1) % PILOT_PRESETS;
            break;
        case SDLK_l:
            v->light = (light_mode)((v->light + 1) % LIGHT_COUNT);
            break;
        case SDLK_r:
            reload(v);
            break;
        default:
            break;
    }
}

// Mouse position in 320x200 units
static void mouse_to_game(int mx, int my, float *x, float *y) {
    float vx, vy, vw, vh;
    if(game_view(&vx, &vy, &vw, &vh)) {
        *x = ((float)mx - vx) * 320.0f / vw;
        *y = ((float)my - vy) * 200.0f / vh;
    }
}

static path shot_file;

static void save_shot(const irect *r, unsigned char *data, bool flip) {
    if(write_rgb_png(&shot_file, r->w, r->h, data, false, flip)) {
        log_info("Viewer: screenshot %s", path_c(&shot_file));
    } else {
        log_error("Viewer: cannot write %s", path_c(&shot_file));
    }
}

static bool parse_spec(viewer *v, const char *spec, char *name, size_t name_size, int *move, int *frame) {
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", spec);
    char *save = buf;
    bool first = true;
    for(char *tok = save; tok != NULL; tok = save) {
        char *comma = strchr(tok, ',');
        save = comma != NULL ? comma + 1 : NULL;
        if(comma != NULL) {
            *comma = '\0';
        }
        if(first) {
            const size_t len = strlen(tok);
            if(len >= name_size) {
                log_error("Viewer: %s is not a file of the game", tok);
                return false;
            }
            memcpy(name, tok, len + 1);
            first = false;
            continue;
        }
        char *eq = strchr(tok, '=');
        if(eq == NULL) {
            log_error("Viewer: %s is not key=value", tok);
            return false;
        }
        *eq = '\0';
        const char *value = eq + 1;
        if(strcmp(tok, "move") == 0 || strcmp(tok, "anim") == 0) {
            *move = atoi(value);
        } else if(strcmp(tok, "frame") == 0) {
            *frame = atoi(value);
        } else if(strcmp(tok, "mode") == 0) {
            v->mode = strcmp(value, "hd") == 0 ? VIEW_HD : (strcmp(value, "classic") == 0 ? VIEW_CLASSIC : VIEW_SPLIT);
        } else if(strcmp(tok, "marks") == 0) {
            v->marks = 0;
            v->marks |= strchr(value, 'o') != NULL ? MARK_OUTLINE : 0;
            v->marks |= strchr(value, 'a') != NULL ? MARK_ANCHOR : 0;
            v->marks |= strchr(value, 'h') != NULL ? MARK_HITS : 0;
            v->marks |= strchr(value, 'd') != NULL ? MARK_DIFF : 0;
        } else if(strcmp(tok, "pilot") == 0) {
            v->pilot = abs(atoi(value)) % PILOT_PRESETS;
        } else if(strcmp(tok, "light") == 0) {
            v->light = strcmp(value, "point") == 0 ? LIGHT_POINT : (strcmp(value, "on") == 0 ? LIGHT_ON : LIGHT_OFF);
        } else if(strcmp(tok, "lightpos") == 0) {
            float x = 0.0f, y = 0.0f;
            if(sscanf(value, "%fx%f", &x, &y) == 2) {
                v->light_x = x;
                v->light_y = y;
            }
        } else {
            log_error("Viewer: unknown setting %s", tok);
            return false;
        }
    }
    return !first;
}

bool art_viewer_run(const char *spec, const path *art_dir, const path *shot) {
    if(!video_hd_presentation() || !video_has_hud()) {
        log_error("Viewer: needs the OpenGL3-HD renderer (--force-renderer=OpenGL3-HD)");
        return false;
    }
    static viewer v;
    memset(&v, 0, sizeof(v));
    v.marks = MARK_ANCHOR;
    v.pilot = 1; // pilot colours, so that colormasks show
    v.light_x = 160.0f;
    v.light_y = 100.0f;
    v.art_dir = art_dir;
    surface_create(&v.backdrop, NATIVE_W, NATIVE_H);
    surface_set_transparency(&v.backdrop, -1);
    char name[64] = "";
    int move = -1, frame = 0;
    if(!parse_spec(&v, spec, name, sizeof(name), &move, &frame) || !viewer_load(&v, name)) {
        viewer_free(&v);
        return false;
    }
    int anim = 0;
    for(int i = 0; i < v.anim_count; i++) {
        if(v.anim_ids[i] == move) {
            anim = i;
        }
    }
    select_anim(&v, anim);
    select_frame(&v, frame);
    if(hd_pack_configured_enabled() && *hd_pack_configured_dir() != 0) {
        v.pack = hd_pack_open(hd_pack_configured_dir());
    }
    log_info("Viewer: %s, %d animations", v.file, v.anim_count);
    // The sprite cache has room for one scene: the game's sprites make way for the viewer's, and back at the end
    video_signal_scene_change();

    const bool test = shot != NULL && path_is_set(shot);
    if(test) {
        shot_file = *shot;
        // Another animation first: nothing of it may be left in the screenshot
        select_anim(&v, anim + 1);
    }
    bool running = true, quit = false;
    int frames = 0;
    uint32_t last = SDL_GetTicks();
    while(running) {
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) {
                running = false;
                quit = true;
            } else if(e.type == SDL_KEYDOWN && !test) {
                handle_key(&v, e.key.keysym.sym);
            } else if(e.type == SDL_KEYUP && !test && e.key.keysym.sym == SDLK_ESCAPE) {
                // When Escape is released, not when it is pressed: the game would see it held, and pause the fight
                running = false;
            } else if(e.type == SDL_MOUSEMOTION && !test) {
                mouse_to_game(e.motion.x, e.motion.y, &v.light_x, &v.light_y);
            }
        }
        const uint32_t now = SDL_GetTicks();
        advance_playback(&v, (unsigned)(now - last));
        last = now;
        render(&v);
        frames++;
        if(test && frames == 3) {
            select_anim(&v, anim);
            select_frame(&v, frame);
        } else if(test && frames == 6) {
            // A few frames first, so that the pack's textures are loaded
            video_schedule_screenshot(save_shot);
            running = false;
        }
        video_render_finish();
        if(!test) {
            SDL_Delay(1);
        }
    }
    viewer_free(&v);
    video_signal_scene_change();
    if(quit) {
        // The window was closed: the game, when the viewer was opened from it, closes too
        SDL_Event e;
        memset(&e, 0, sizeof(e));
        e.type = SDL_QUIT;
        SDL_PushEvent(&e);
    }
    return true;
}
