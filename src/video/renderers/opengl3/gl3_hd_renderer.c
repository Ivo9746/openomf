/**
 * @file gl3_hd_renderer.c
 * @brief HD renderer ("OpenGL3-HD").
 *
 * Every frame is drawn twice from the same draw calls:
 *
 * 1. The classic pipeline, unchanged: indexed sprites into the paletted framebuffer at 320x200 (times fb_scale),
 *    resolved through the palette (rgba.frag) into the "classic" image. hd_plain.frag also resolves the same
 *    framebuffer with the live palette only, into the "plain" image.
 * 2. The HD layer at output resolution: one instanced quad per sprite, in drawing order (hd_sprite.*). A sprite
 *    with HD art in the pack writes its premultiplied art; pilot colours come from the colormask and the palette,
 *    flashes, fades and remaps from comparing the live palette with the base palette at the original pixel. A
 *    sprite without HD art cuts a hole (alpha 0) in the layer. Shadows, translucent and additive sprites are not
 *    drawn here: they changed the classic image only.
 * 3. hd_post.frag: where the HD layer is empty the classic pixel is shown as it is, so without HD art the result
 *    is the Original image. Elsewhere the HD colour gets the change that framebuffer effects made to the classic
 *    pixel (classic versus plain).
 *
 * With lighting or bloom (docs/hd-remaster/19-phase8-results.md) step 3 is hd_scene.frag instead: the same
 * picture, lit by the arena light and point lights and with the normal and emissive maps of the "material" layer
 * (the sprites drawn once more, see hd_sprite.frag), into a half-float image. hd_bloom_*.frag make the glow from the
 * light brighter than white, and hd_final.frag adds it and rolls off what is brighter than the screen can show.
 * Soft shadows are drawn into the HD layer in the game's order, like a sprite.
 *
 * Parallax (docs/hd-remaster/20-phase9-results.md): a background with layers in the pack is drawn as those layers,
 * each moved against the screen shake by how far away it is, so that far layers shake less than the playfield. The
 * classic image still gets the original background (for the palette state under it).
 *
 * The simulation is never touched: HD art is looked up by the fingerprint of the original image being drawn.
 *
 * Widescreen (arenas only, FBUFOPT_WIDE): the view is 320 + 2E units wide, E units beside the playfield on each
 * side (E fits the window, at most 21:9). The background is mirrored into the side areas, playfield draws are
 * clipped to the 320x200 playfield so that nothing from the game shows beside it, and HUD draws are moved to
 * their edge of the view (video_set_anchor). Every pass then works on the wider view.
 */

#include "video/renderers/opengl3/gl3_hd_renderer.h"
#include "video/renderers/common.h"
#include "video/renderers/opengl3/sdl_window.h"

#include "video/renderers/opengl3/helpers/bindings.h"
#include "video/renderers/opengl3/helpers/object_array.h"
#include "video/renderers/opengl3/helpers/palette.h"
#include "video/renderers/opengl3/helpers/remaps.h"
#include "video/renderers/opengl3/helpers/render_target.h"
#include "video/renderers/opengl3/helpers/shaders.h"
#include "video/renderers/opengl3/helpers/texture.h"
#include "video/renderers/opengl3/helpers/texture_atlas.h"
#include "video/renderers/opengl3/helpers/vao.h"
#include "video/renderers/opengl3/helpers/vbo.h"

#include "resources/frame_key.h"
#include "utils/allocator.h"
#include "utils/hashmap.h"
#include "utils/log.h"
#include "utils/miscmath.h"
#include "video/enums.h"
#include "video/hd_pack.h"
#include "video/vga_state.h"

#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <string.h>

#define TEX_UNIT_ATLAS 0
#define TEX_UNIT_FBO 1
#define TEX_UNIT_CLASSIC 2
#define TEX_UNIT_REMAPS 3
#define TEX_UNIT_PALETTE 4
#define TEX_UNIT_BASE_PALETTE 5
#define TEX_UNIT_PLAIN 6
#define TEX_UNIT_HD_LAYER 7
#define TEX_UNIT_HD_ALBEDO 8
#define TEX_UNIT_HD_MASK 9
#define TEX_UNIT_FX 10
#define TEX_UNIT_HD_NORMAL 11
#define TEX_UNIT_HD_EMISSIVE 12
#define TEX_UNIT_MATERIAL 13
#define TEX_UNIT_SCENE 14
#define TEX_UNIT_BLOOM 15 // all bloom levels: the one that is read is bound before each pass (16 units in all)
#define TEX_UNIT_HUD_FONT TEX_UNIT_BLOOM // the HUD pass comes after bloom and binds its font before it draws
#define BLOOM_LEVELS 5
#define SOFT_SHADOW_FLATNESS 0.25f // half height of a soft shadow, as a part of its half width
// params.y bits of an instance (besides the flip mode and has-colormask, see hd_sprite.frag)
#define INSTANCE_HUD 8
#define INSTANCE_SOFT_SHADOW 16
#define INSTANCE_NORMAL 32
#define INSTANCE_EMISSIVE 64
#define INSTANCE_BACKDROP                                                                                              \
    128                    // a parallax layer: its quad is BACKDROP_MARGIN units larger than its art on every side,
                           // the margin in units in params.w >> 16
#define BACKDROP_MARGIN 24 // units: shakes up to this far show no edge of a far layer
#define NATIVE_W 320
#define NATIVE_H 200

#define MAX_INSTANCES 2048 // same as the classic object array
#define MAX_RUNS 512
#define MAX_PARTICLES 4096         // EFFECTS_MAX_PARTICLES
#define HD_TEXTURE_IDLE_FRAMES 600 // free HD texture arrays unused for this many frames
#define GUID_CACHE_LIMIT 65536
#define HD_MAX_MIP_LEVEL 1     // the pack's 2-texel gutter keeps mip level 1 clean
#define MAX_SEGMENTS 256       // runs of draws that are clipped to the playfield, or not
#define WIDE_MAX_EXTENSION 120 // units beside the playfield at 21:9: (240 * 21 / 9 - 320) / 2
#define VIEW_UNITS_H 240       // 320x200 is shown at 4:3: a unit is 1.2 times as tall as it is wide

typedef struct hd_instance {
    GLfloat dst[4];  // destination rectangle in 320x200 units
    GLfloat hd[4];   // HD art rectangle in texels; width 0 = no HD art
    GLint src[4];    // original image rectangle in the index atlas
    GLint params[4]; // layer, flip mode | has colormask << 2, transparent index, options
    GLint pal[4];    // palette offset, palette limit, remap row, opacity
} hd_instance;

// One rectangle, or half of one (two colours of its three), or a letter of the HUD: an instance of hd_hud.vert
typedef struct hud_quad {
    GLfloat rect[4];   // view units: x, y, width, height
    GLfloat uv[4];     // letters: cell in the font's distance field, in texels
    GLfloat top[4];    // premultiplied
    GLfloat bottom[4]; // premultiplied; letters: outline
    GLfloat params[4]; // kind, outline width (texels), spread (texels), unused
} hud_quad;

#define MAX_HUD_QUADS (2 * VIDEO_HUD_MAX_ITEMS)
#define HUD_OUTLINE_DEFAULT 0.4f // font pixels of outline around HUD letters

typedef struct hd_run {
    int start;
    int count;
    int file;  // texture array the run's HD sprites use; -1 = original sprites only
    bool clip; // clipped to the playfield
} hd_run;

typedef struct draw_segment {
    int start; // first draw (object array item) of the segment
    bool clip; // clipped to the playfield
} draw_segment;

typedef struct hd_texture {
    GLuint albedo;
    GLuint mask;
    GLuint normal;   // 0: flat
    GLuint emissive; // 0: none
    int size;
    int layers;
    uint64_t last_used;
    bool failed; // could not be read: its frames are drawn from the original sprites
} hd_texture;

typedef struct gl3_hd_context {
    SDL_Window *window;
    SDL_GLContext *gl_context;
    texture_atlas *atlas;
    object_array *objects;
    gl_palette *palette;
    gl_palette *base_palette;
    render_target *paletted_target;
    render_target *classic_target;
    render_target *plain_target;
    render_target *hd_target;
    int hd_w;
    int hd_h;
    remaps *remaps;

    GLuint instance_vbo;
    GLuint instance_vao;
    hd_instance instances[MAX_INSTANCES];
    int instance_count;
    hd_run runs[MAX_RUNS];
    int run_count;

    // Particles: drawn into their own layer, which the last pass puts over the image
    render_target *fx_target;
    int fx_w;
    int fx_h;
    GLuint fx_vbo;
    GLuint fx_vao;
    video_particle fx[MAX_PARTICLES];
    int fx_count;
    bool fx_drawn; // the particle layer has something this frame

    // HD HUD: set by draw_hud() for one frame, drawn over the finished picture
    video_hud_item hud_items[VIDEO_HUD_MAX_ITEMS];
    int hud_count;
    const video_hud_font *hud_font;
    uint32_t hud_font_id; // font in hud_font_tex
    GLuint hud_font_tex;
    GLfloat hud_font_size[2];
    hud_quad hud_quads[MAX_HUD_QUADS];
    GLuint hud_vbo;
    GLuint hud_vao;
    vga_palette live_palette; // the palette as it is shown (fades included), for the HUD's colours

    // Lighting and bloom: set by set_lighting() for one frame
    video_lighting lighting;
    bool lighting_set;
    render_target *material_target;
    render_target *scene_target;
    int scene_w;
    int scene_h;
    render_target *bloom_targets[BLOOM_LEVELS];
    int bloom_w[BLOOM_LEVELS];
    int bloom_h[BLOOM_LEVELS];

    hd_pack *pack;
    hd_texture textures[HD_PACK_MAX_FILES];
    GLuint empty_array;
    hashmap hd_by_guid; // surface guid -> const hd_pack_entry * (NULL: no HD art)
    vga_palette base_copy;
    bool base_uploaded;
    uint64_t frame;

    int viewport_w;
    int viewport_h;
    int screen_w;
    int screen_h;
    int fb_scale;
    bool fullscreen;
    bool vsync;
    int aspect;
    int scaling_mode;
    float target_move_x; // screen shake, in units (fractions with screen shake v2)
    float target_move_y;
    bool draw_atlas;
    irect culling_area;

    uint64_t framerate_limit; // frame period in performance counter ticks, 0 = no limit
    uint64_t next_frame;      // when the next frame may start (frame pacing), 0 = no schedule yet
    uint64_t last_present;    // when the last frame was handed to the window system

    object_array_blend_mode current_blend_mode;
    GLuint palette_prog_id;
    GLuint rgba_prog_id;
    GLuint plain_prog_id;
    GLuint sprite_prog_id;
    GLuint post_prog_id;
    GLuint debug_atlas_prog_id;
    GLuint fx_prog_id;
    GLuint scene_prog_id;
    GLuint bloom_down_prog_id;
    GLuint bloom_up_prog_id;
    GLuint final_prog_id;
    GLuint hud_prog_id;

    video_screenshot_signal screenshot_cb;

    // Widescreen
    int view_e;              // units beside the playfield on each side; 0 = 4:3
    video_anchor anchor;     // of the next draws
    float anchor_amount;     // how far left and right anchored draws move to their edge (0..1)
    bool drawing_background; // draw_background() is drawing: not clipped
    bool classic_only;       // draw_surface() draws into the classic image only (the HD layer gets parallax layers)
    unsigned int background_guid; // surface whose fingerprint is in background_fingerprint
    uint64_t background_fingerprint;
    bool background_original;
    draw_segment segments[MAX_SEGMENTS];
    int segment_count;
    int draw_count;         // draws in the object array this frame
    uint64_t clipped_draws; // playfield draws that reached beside the playfield (logged at exit)
} gl3_hd_context;

static renderer_availability get_availability(void) {
    // Dual-source blending (hd_sprite.frag) is core in OpenGL 3.3.
    return has_gl_available(3, 3) ? RENDERER_HEALTHY : RENDERER_UNAVAILABLE;
}

static const char *get_description(void) {
    return "OpenGL 3.3 renderer for HD art packs";
}

static const char *get_name(void) {
    return "OpenGL3-HD";
}

static void set_framerate_limit(gl3_hd_context *ctx, int framerate_limit) {
    if(framerate_limit == 0) {
        ctx->framerate_limit = 0;
    } else {
        ctx->framerate_limit = (1.0 / framerate_limit) * SDL_GetPerformanceFrequency();
    }
    ctx->next_frame = 0;
}

// Frame pacing: frames start on a fixed schedule, one period apart, so that rounding and oversleeping do not add
// up. Sleep while the next start is more than PACE_SPIN_US away (SDL_Delay is only good to about a millisecond),
// then wait out the rest in a busy loop. A frame that is late by less than a period is caught up; one that is later
// starts a new schedule. The wait comes after the swap, before the next frame polls input, so it adds no latency.
#define PACE_SPIN_US 2000

static void pace_frame(gl3_hd_context *ctx) {
    const uint64_t period = ctx->framerate_limit;
    uint64_t now = SDL_GetPerformanceCounter();
    if(ctx->next_frame == 0 || now > ctx->next_frame + period) {
        ctx->next_frame = now + period;
        return;
    }
    const uint64_t spin = SDL_GetPerformanceFrequency() * PACE_SPIN_US / 1000000;
    while(now + spin < ctx->next_frame) {
        SDL_Delay(1);
        now = SDL_GetPerformanceCounter();
    }
    while(now < ctx->next_frame) {
        now = SDL_GetPerformanceCounter();
    }
    ctx->next_frame += period;
}

// ---------------------------------------------------------------------------------------------------------------
// HD texture arrays

static void bind_array(GLuint unit, GLuint id) {
    binding_active_tex(unit);
    glBindTexture(GL_TEXTURE_2D_ARRAY, id);
}

static GLuint create_array(int size, int layers, const uint8_t *data) {
    GLuint id = 0;
    glGenTextures(1, &id);
    bind_array(TEX_UNIT_HD_ALBEDO, id);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, data != NULL ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, data != NULL ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_LEVEL, data != NULL ? HD_MAX_MIP_LEVEL : 0);
    if(data != NULL) {
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, size, size, layers, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    } else {
        static const uint8_t zero[4] = {0, 0, 0, 0};
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    }
    return id;
}

static void free_texture(hd_texture *t) {
    if(t->albedo != 0) {
        glDeleteTextures(1, &t->albedo);
    }
    if(t->mask != 0) {
        glDeleteTextures(1, &t->mask);
    }
    if(t->normal != 0) {
        glDeleteTextures(1, &t->normal);
    }
    if(t->emissive != 0) {
        glDeleteTextures(1, &t->emissive);
    }
    memset(t, 0, sizeof(hd_texture));
}

// Read a texture array of the pack, the first time one of its frames is drawn.
static bool use_texture(gl3_hd_context *ctx, int file) {
    hd_texture *t = &ctx->textures[file];
    if(t->albedo != 0) {
        t->last_used = ctx->frame;
        return true;
    }
    if(t->failed) {
        return false;
    }
    int size = 0, layers = 0;
    uint8_t *data = NULL;
    if(!hd_pack_read_array(ctx->pack, file, false, &size, &layers, &data)) {
        t->failed = true;
        return false;
    }
    t->albedo = create_array(size, layers, data);
    omf_free(data);
    t->size = size;
    t->layers = layers;
    if(hd_pack_file_has_mask(ctx->pack, file)) {
        int mask_size = 0, mask_layers = 0;
        if(!hd_pack_read_array(ctx->pack, file, true, &mask_size, &mask_layers, &data)) {
            free_texture(t);
            t->failed = true;
            return false;
        }
        if(mask_size != size || mask_layers != layers) {
            log_error("HD pack: the colormask array of %s has another layout than its art",
                      hd_pack_file_stem(ctx->pack, file));
            omf_free(data);
            free_texture(t);
            t->failed = true;
            return false;
        }
        t->mask = create_array(size, layers, data);
        omf_free(data);
    }
    // Normal and emissive maps are optional: without them the art is flat and does not glow.
    const hd_pack_array extra[2] = {HD_PACK_ARRAY_NORMAL, HD_PACK_ARRAY_EMISSIVE};
    GLuint *extra_ids[2] = {&t->normal, &t->emissive};
    for(int i = 0; i < 2; i++) {
        int extra_size = 0, extra_layers = 0;
        if(!hd_pack_has_array(ctx->pack, file, extra[i]) ||
           !hd_pack_read_array_of(ctx->pack, file, extra[i], &extra_size, &extra_layers, &data)) {
            continue;
        }
        if(extra_size != size || extra_layers != layers) {
            log_error("HD pack: the %s array of %s has another layout than its art: not used",
                      i == 0 ? "normal" : "emissive", hd_pack_file_stem(ctx->pack, file));
        } else {
            *extra_ids[i] = create_array(size, layers, data);
        }
        omf_free(data);
    }
    t->last_used = ctx->frame;
    log_info("HD pack: loaded %s (%d x %dx%d%s%s%s)", hd_pack_file_stem(ctx->pack, file), layers, size, size,
             t->mask != 0 ? ", with colormask" : "", t->normal != 0 ? ", normal map" : "",
             t->emissive != 0 ? ", emissive map" : "");
    return true;
}

static void free_idle_textures(gl3_hd_context *ctx) {
    for(int i = 0; i < HD_PACK_MAX_FILES; i++) {
        hd_texture *t = &ctx->textures[i];
        if(t->albedo != 0 && ctx->frame - t->last_used > HD_TEXTURE_IDLE_FRAMES) {
            log_debug("HD pack: freeing %s", hd_pack_file_stem(ctx->pack, i));
            free_texture(t);
        }
    }
}

static void close_pack(gl3_hd_context *ctx) {
    for(int i = 0; i < HD_PACK_MAX_FILES; i++) {
        free_texture(&ctx->textures[i]);
    }
    hashmap_clear(&ctx->hd_by_guid);
    hd_pack_close(&ctx->pack);
}

static void open_pack(gl3_hd_context *ctx) {
    close_pack(ctx);
    const char *dir = hd_pack_configured_dir();
    if(!hd_pack_configured_enabled()) {
        log_info("HD renderer: HD art is switched off (Original+)");
        return;
    }
    if(*dir == 0) {
        log_info("HD renderer: no HD pack configured (Original+)");
        return;
    }
    ctx->pack = hd_pack_open(dir);
    if(ctx->pack == NULL) {
        log_info("HD renderer: no HD pack in %s (Original+)", dir);
    }
}

// Fingerprint of an original image (as sprite_original_fingerprint()); false for images that are not original:
// those only use palette indexes below 256.
static bool original_fingerprint(const surface *sur, uint64_t *out) {
    uint64_t fingerprint = frame_fingerprint_begin(sur->w, sur->h, sur->transparent);
    for(int i = 0; i < sur->w * sur->h; i++) {
        if(((unsigned)sur->data[i] >> 8) != 0) {
            return false;
        }
        fingerprint = frame_fingerprint_add(fingerprint, (uint8_t)sur->data[i]);
    }
    *out = fingerprint;
    return true;
}

// The pack entry for the image being drawn, by the fingerprint of its pixels; NULL when there is no HD art.
static const hd_pack_entry *find_hd_art(gl3_hd_context *ctx, const surface *sur) {
    if(ctx->pack == NULL || sur->data == NULL) {
        return NULL;
    }
    void *value = NULL;
    if(hashmap_get_int(&ctx->hd_by_guid, sur->guid, &value, NULL) == 0) {
        const hd_pack_entry *cached;
        memcpy((void *)&cached, value, sizeof(cached));
        return cached;
    }
    if(hashmap_size(&ctx->hd_by_guid) >= GUID_CACHE_LIMIT) {
        hashmap_clear(&ctx->hd_by_guid);
    }
    const hd_pack_entry *entry = NULL;
    uint64_t fingerprint = 0;
    if(original_fingerprint(sur, &fingerprint)) {
        entry = hd_pack_find(ctx->pack, fingerprint);
    }
    hashmap_put_int(&ctx->hd_by_guid, sur->guid, (void *)&entry, sizeof(entry));
    return entry;
}

// ---------------------------------------------------------------------------------------------------------------
// Context

#define INSTANCE_FIELD(base, field) ((const void *)(uintptr_t)((base) + offsetof(hd_instance, field)))

static void set_instance_layout(size_t first_instance) {
    const GLsizei stride = sizeof(hd_instance);
    const size_t base = first_instance * sizeof(hd_instance);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, INSTANCE_FIELD(base, dst));
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, INSTANCE_FIELD(base, hd));
    glVertexAttribIPointer(2, 4, GL_INT, stride, INSTANCE_FIELD(base, src));
    glVertexAttribIPointer(3, 4, GL_INT, stride, INSTANCE_FIELD(base, params));
    glVertexAttribIPointer(4, 4, GL_INT, stride, INSTANCE_FIELD(base, pal));
}

#define PARTICLE_FIELD(field) ((const void *)(uintptr_t)offsetof(video_particle, field))

static void create_particle_buffer(gl3_hd_context *ctx) {
    ctx->fx_vbo = vbo_create(sizeof(ctx->fx));
    ctx->fx_vao = vao_create();
    bindings_bind_vbo(ctx->fx_vbo);
    const GLsizei stride = sizeof(video_particle);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, PARTICLE_FIELD(x));
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, stride, PARTICLE_FIELD(size));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, PARTICLE_FIELD(r));
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, PARTICLE_FIELD(shape));
    for(GLuint i = 0; i < 4; i++) {
        glEnableVertexAttribArray(i);
        glVertexAttribDivisor(i, 1);
    }
}

#define HUD_FIELD(field) ((const void *)(uintptr_t)offsetof(hud_quad, field))

static void create_hud_buffer(gl3_hd_context *ctx) {
    ctx->hud_vbo = vbo_create(sizeof(ctx->hud_quads));
    ctx->hud_vao = vao_create();
    bindings_bind_vbo(ctx->hud_vbo);
    const GLsizei stride = sizeof(hud_quad);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, HUD_FIELD(rect));
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, HUD_FIELD(uv));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, HUD_FIELD(top));
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, HUD_FIELD(bottom));
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride, HUD_FIELD(params));
    for(GLuint i = 0; i < 5; i++) {
        glEnableVertexAttribArray(i);
        glVertexAttribDivisor(i, 1);
    }
}

static void create_instance_buffer(gl3_hd_context *ctx) {
    ctx->instance_vbo = vbo_create(sizeof(ctx->instances));
    ctx->instance_vao = vao_create();
    bindings_bind_vbo(ctx->instance_vbo);
    set_instance_layout(0);
    for(GLuint i = 0; i < 5; i++) {
        glEnableVertexAttribArray(i);
        glVertexAttribDivisor(i, 1);
    }
}

static int view_w(const gl3_hd_context *ctx) {
    return NATIVE_W + 2 * ctx->view_e;
}

static void create_classic_targets(gl3_hd_context *ctx) {
    const int fb_w = view_w(ctx) * ctx->fb_scale;
    const int fb_h = NATIVE_H * ctx->fb_scale;
    ctx->paletted_target = render_target_create(TEX_UNIT_FBO, fb_w, fb_h, GL_RGBA16, GL_RGBA, GL_NEAREST);
    ctx->classic_target = render_target_create(TEX_UNIT_CLASSIC, fb_w, fb_h, GL_RGBA8, GL_RGBA, GL_NEAREST);
    ctx->plain_target = render_target_create(TEX_UNIT_PLAIN, fb_w, fb_h, GL_RGBA8, GL_RGBA, GL_NEAREST);
}

static void free_classic_targets(gl3_hd_context *ctx) {
    render_target_free(&ctx->paletted_target);
    render_target_free(&ctx->classic_target);
    render_target_free(&ctx->plain_target);
}

// Sprites are drawn in game units: the view goes from -E to 320 + E.
static void bind_view_uniforms(const gl3_hd_context *ctx) {
    GLfloat view_matrix[16];
    ortho2d(view_matrix, (GLfloat)-ctx->view_e, (GLfloat)(NATIVE_W + ctx->view_e), NATIVE_H, 0.0f);
    activate_program(ctx->palette_prog_id);
    bind_uniform_4fv(ctx->palette_prog_id, "projection", view_matrix);
    activate_program(ctx->sprite_prog_id);
    bind_uniform_4fv(ctx->sprite_prog_id, "projection", view_matrix);
    bind_uniform_1i(ctx->sprite_prog_id, "origin_x", ctx->view_e);
    activate_program(ctx->fx_prog_id);
    bind_uniform_4fv(ctx->fx_prog_id, "projection", view_matrix);
    activate_program(ctx->hud_prog_id);
    bind_uniform_4fv(ctx->hud_prog_id, "projection", view_matrix);
    bind_uniform_1i(ctx->hud_prog_id, "font", TEX_UNIT_HUD_FONT);
}

static void bind_program_uniforms(const gl3_hd_context *ctx) {
    GLfloat projection_matrix[16];
    ortho2d(projection_matrix, 0.0f, NATIVE_W, NATIVE_H, 0.0f);

    activate_program(ctx->palette_prog_id);
    bind_uniform_1i(ctx->palette_prog_id, "atlas", TEX_UNIT_ATLAS);
    bind_uniform_1i(ctx->palette_prog_id, "remaps", TEX_UNIT_REMAPS);

    activate_program(ctx->rgba_prog_id);
    bind_uniform_4fv(ctx->rgba_prog_id, "projection", projection_matrix);
    bind_uniform_1i(ctx->rgba_prog_id, "palette", TEX_UNIT_PALETTE);
    bind_uniform_1i(ctx->rgba_prog_id, "framebuffer", TEX_UNIT_FBO);
    bind_uniform_1i(ctx->rgba_prog_id, "remaps", TEX_UNIT_REMAPS);

    activate_program(ctx->plain_prog_id);
    bind_uniform_4fv(ctx->plain_prog_id, "projection", projection_matrix);
    bind_uniform_1i(ctx->plain_prog_id, "palette", TEX_UNIT_PALETTE);
    bind_uniform_1i(ctx->plain_prog_id, "framebuffer", TEX_UNIT_FBO);

    activate_program(ctx->sprite_prog_id);
    bind_uniform_1i(ctx->sprite_prog_id, "atlas", TEX_UNIT_ATLAS);
    bind_uniform_1i(ctx->sprite_prog_id, "remaps", TEX_UNIT_REMAPS);
    bind_uniform_1i(ctx->sprite_prog_id, "palette", TEX_UNIT_PALETTE);
    bind_uniform_1i(ctx->sprite_prog_id, "base_palette", TEX_UNIT_BASE_PALETTE);
    bind_uniform_1i(ctx->sprite_prog_id, "hd_albedo", TEX_UNIT_HD_ALBEDO);
    bind_uniform_1i(ctx->sprite_prog_id, "hd_mask", TEX_UNIT_HD_MASK);
    bind_uniform_1i(ctx->sprite_prog_id, "hd_normal", TEX_UNIT_HD_NORMAL);
    bind_uniform_1i(ctx->sprite_prog_id, "hd_emissive", TEX_UNIT_HD_EMISSIVE);
    bind_uniform_1i(ctx->sprite_prog_id, "pass_mode", 0);

    activate_program(ctx->post_prog_id);
    bind_uniform_4fv(ctx->post_prog_id, "projection", projection_matrix);
    bind_uniform_1i(ctx->post_prog_id, "classic", TEX_UNIT_CLASSIC);
    bind_uniform_1i(ctx->post_prog_id, "plain", TEX_UNIT_PLAIN);
    bind_uniform_1i(ctx->post_prog_id, "hd", TEX_UNIT_HD_LAYER);
    bind_uniform_1i(ctx->post_prog_id, "fx", TEX_UNIT_FX);
    bind_uniform_1i(ctx->post_prog_id, "has_fx", 0);

    activate_program(ctx->scene_prog_id);
    bind_uniform_4fv(ctx->scene_prog_id, "projection", projection_matrix);
    bind_uniform_1i(ctx->scene_prog_id, "classic", TEX_UNIT_CLASSIC);
    bind_uniform_1i(ctx->scene_prog_id, "plain", TEX_UNIT_PLAIN);
    bind_uniform_1i(ctx->scene_prog_id, "hd", TEX_UNIT_HD_LAYER);
    bind_uniform_1i(ctx->scene_prog_id, "fx", TEX_UNIT_FX);
    bind_uniform_1i(ctx->scene_prog_id, "material", TEX_UNIT_MATERIAL);
    bind_uniform_1i(ctx->scene_prog_id, "has_fx", 0);

    activate_program(ctx->bloom_down_prog_id);
    bind_uniform_4fv(ctx->bloom_down_prog_id, "projection", projection_matrix);
    activate_program(ctx->bloom_up_prog_id);
    bind_uniform_4fv(ctx->bloom_up_prog_id, "projection", projection_matrix);

    activate_program(ctx->final_prog_id);
    bind_uniform_4fv(ctx->final_prog_id, "projection", projection_matrix);
    bind_uniform_1i(ctx->final_prog_id, "scene", TEX_UNIT_SCENE);
    bind_uniform_1i(ctx->final_prog_id, "bloom", TEX_UNIT_BLOOM);

    activate_program(ctx->debug_atlas_prog_id);
    bind_uniform_4fv(ctx->debug_atlas_prog_id, "projection", projection_matrix);
    bind_uniform_1i(ctx->debug_atlas_prog_id, "palette", TEX_UNIT_PALETTE);
    bind_uniform_1i(ctx->debug_atlas_prog_id, "atlas", TEX_UNIT_ATLAS);

    bind_view_uniforms(ctx);
}

// Switch between 4:3 (0) and a wider view: the classic framebuffers get the view's width.
static void set_view_extension(gl3_hd_context *ctx, int e) {
    if(e == ctx->view_e) {
        return;
    }
    ctx->view_e = e;
    free_classic_targets(ctx);
    create_classic_targets(ctx);
    bind_view_uniforms(ctx);
    if(e > 0) {
        log_info("HD renderer: widescreen view, %d units beside the playfield (%dx%d)", e, view_w(ctx), NATIVE_H);
    }
}

// The widest view that fits the window, up to 21:9; 0 when the window is not wider than 4:3.
static int wide_extension(const gl3_hd_context *ctx) {
    if(ctx->viewport_h <= 0) {
        return 0;
    }
    const int units = (int)((long long)VIEW_UNITS_H * ctx->viewport_w / ctx->viewport_h);
    return clamp((units - NATIVE_W) / 2, 0, WIDE_MAX_EXTENSION);
}

static void delete_programs(gl3_hd_context *ctx) {
    GLuint *programs[] = {&ctx->palette_prog_id,  &ctx->rgba_prog_id,  &ctx->plain_prog_id,
                          &ctx->sprite_prog_id,   &ctx->post_prog_id,  &ctx->debug_atlas_prog_id,
                          &ctx->fx_prog_id,       &ctx->scene_prog_id, &ctx->bloom_down_prog_id,
                          &ctx->bloom_up_prog_id, &ctx->final_prog_id, &ctx->hud_prog_id};
    for(unsigned i = 0; i < sizeof(programs) / sizeof(programs[0]); i++) {
        if(*programs[i] != 0) {
            delete_program(*programs[i]);
            *programs[i] = 0;
        }
    }
}

static bool create_programs(gl3_hd_context *ctx) {
    return create_program(&ctx->palette_prog_id, "palette.vert", "palette.frag") &&
           create_program(&ctx->rgba_prog_id, "rgba.vert", "rgba.frag") &&
           create_program(&ctx->plain_prog_id, "rgba.vert", "hd_plain.frag") &&
           create_program(&ctx->sprite_prog_id, "hd_sprite.vert", "hd_sprite.frag") &&
           create_program(&ctx->post_prog_id, "hd_post.vert", "hd_post.frag") &&
           create_program(&ctx->debug_atlas_prog_id, "rgba.vert", "debug_atlas.frag") &&
           create_program(&ctx->fx_prog_id, "hd_particle.vert", "hd_particle.frag") &&
           create_program(&ctx->scene_prog_id, "hd_post.vert", "hd_scene.frag") &&
           create_program(&ctx->bloom_down_prog_id, "hd_post.vert", "hd_bloom_down.frag") &&
           create_program(&ctx->bloom_up_prog_id, "hd_post.vert", "hd_bloom_up.frag") &&
           create_program(&ctx->final_prog_id, "hd_post.vert", "hd_final.frag") &&
           create_program(&ctx->hud_prog_id, "hd_hud.vert", "hd_hud.frag");
}

static bool setup_context(void *userdata, int window_w, int window_h, bool fullscreen, bool vsync, int aspect,
                          int framerate_limit, int fb_scale, int scaling_mode) {
    gl3_hd_context *ctx = userdata;
    if(SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        log_error("Unable to initialize SDL video subsystem: %s", SDL_GetError());
        return false;
    }
    ctx->screen_w = window_w;
    ctx->screen_h = window_h;
    ctx->fullscreen = fullscreen;
    ctx->fb_scale = fb_scale;
    ctx->vsync = vsync;
    ctx->aspect = aspect;
    ctx->scaling_mode = scaling_mode;
    ctx->target_move_x = 0;
    ctx->background_guid = UINT_MAX; // no background fingerprint yet
    ctx->target_move_y = 0;
    ctx->current_blend_mode = MODE_SET;
    ctx->next_frame = 0;
    set_framerate_limit(ctx, framerate_limit);
    if(scaling_mode != 0) {
        log_info("HD renderer: the scaling filter setting is not used, the HD layer is drawn at output resolution");
    }

    if(!create_window(&ctx->window, window_w, window_h, fullscreen)) {
        goto error_0;
    }
    if(!create_gl_context(&ctx->gl_context, ctx->window)) {
        goto error_1;
    }
    if(!set_vsync(ctx->vsync)) {
        goto error_2;
    }
    if(!create_programs(ctx)) {
        delete_programs(ctx);
        goto error_2;
    }

    SDL_GL_GetDrawableSize(ctx->window, &ctx->viewport_w, &ctx->viewport_h);
    glClearColor(0.0, 0.0, 0.0, 1.0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);

    ctx->atlas = atlas_create(TEX_UNIT_ATLAS, 2048, 2048);
    ctx->objects = object_array_create(2048.0f, 2048.0f);
    ctx->palette = gl_palette_create(TEX_UNIT_PALETTE);
    ctx->base_palette = gl_palette_create(TEX_UNIT_BASE_PALETTE);
    ctx->remaps = remaps_create(TEX_UNIT_REMAPS);
    ctx->view_e = 0;
    create_classic_targets(ctx);
    create_instance_buffer(ctx);
    create_particle_buffer(ctx);
    create_hud_buffer(ctx);
    ctx->empty_array = create_array(1, 1, NULL);
    bind_array(TEX_UNIT_HD_NORMAL, ctx->empty_array);
    bind_array(TEX_UNIT_HD_EMISSIVE, ctx->empty_array);
    hashmap_create(&ctx->hd_by_guid);
    ctx->base_uploaded = false;
    vga_state_mark_dirty();

    bind_program_uniforms(ctx);
    open_pack(ctx);

    log_info("OpenGL3-HD renderer initialized!");
    return true;

error_2:
    SDL_GL_DeleteContext(ctx->gl_context);
error_1:
    SDL_DestroyWindow(ctx->window);
error_0:
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return false;
}

static void get_context_state(void *userdata, int *window_w, int *window_h, bool *fullscreen, bool *vsync, int *aspect,
                              int *fb_scale) {
    gl3_hd_context *ctx = userdata;
    if(window_w != NULL) {
        *window_w = ctx->screen_w;
    }
    if(window_h != NULL) {
        *window_h = ctx->screen_h;
    }
    if(fullscreen != NULL) {
        *fullscreen = ctx->fullscreen;
    }
    if(vsync != NULL) {
        *vsync = ctx->vsync;
    }
    if(aspect != NULL) {
        *aspect = ctx->aspect;
    }
    if(fb_scale != NULL) {
        *fb_scale = ctx->fb_scale;
    }
}

static bool reset_context_with(void *userdata, int window_w, int window_h, bool fullscreen, bool vsync, int aspect,
                               int framerate_limit, int fb_scale, int scaling_mode) {
    gl3_hd_context *ctx = userdata;
    ctx->screen_w = window_w;
    ctx->screen_h = window_h;
    ctx->fullscreen = fullscreen;
    ctx->vsync = vsync;
    ctx->aspect = aspect;
    ctx->scaling_mode = scaling_mode;

    set_framerate_limit(ctx, framerate_limit);
    bool success = resize_window(ctx->window, window_w, window_h, fullscreen);
    success = set_vsync(ctx->vsync) && success;

    if(ctx->fb_scale != fb_scale) {
        ctx->fb_scale = fb_scale;
        free_classic_targets(ctx);
        create_classic_targets(ctx);
    }
    SDL_GL_GetDrawableSize(ctx->window, &ctx->viewport_w, &ctx->viewport_h);
    log_info("OpenGL3-HD renderer reset.");
    return success;
}

// video_reinit_renderer(): read the HD settings again (pack folder, HD art on or off).
static void reset_context(void *userdata) {
    gl3_hd_context *ctx = userdata;
    open_pack(ctx);
}

static void close_context(void *userdata) {
    gl3_hd_context *ctx = userdata;
    if(ctx->clipped_draws > 0) {
        log_info("HD renderer: %llu playfield draws reached beside the playfield and were clipped",
                 (unsigned long long)ctx->clipped_draws);
    }
    close_pack(ctx);
    hashmap_free(&ctx->hd_by_guid);
    if(ctx->empty_array != 0) {
        glDeleteTextures(1, &ctx->empty_array);
        ctx->empty_array = 0;
    }
    vbo_free(ctx->instance_vbo);
    vao_free(ctx->instance_vao);
    vbo_free(ctx->fx_vbo);
    vao_free(ctx->fx_vao);
    vbo_free(ctx->hud_vbo);
    vao_free(ctx->hud_vao);
    if(ctx->hud_font_tex != 0) {
        texture_free(TEX_UNIT_HUD_FONT, ctx->hud_font_tex);
        ctx->hud_font_tex = 0;
    }
    render_target_free(&ctx->fx_target);
    render_target_free(&ctx->hd_target);
    render_target_free(&ctx->material_target);
    render_target_free(&ctx->scene_target);
    for(int i = 0; i < BLOOM_LEVELS; i++) {
        render_target_free(&ctx->bloom_targets[i]);
    }
    free_classic_targets(ctx);
    remaps_free(&ctx->remaps);
    gl_palette_free(&ctx->palette);
    gl_palette_free(&ctx->base_palette);
    object_array_free(&ctx->objects);
    atlas_free(&ctx->atlas);
    delete_programs(ctx);
    SDL_GL_DeleteContext(ctx->gl_context);
    SDL_DestroyWindow(ctx->window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    log_info("OpenGL3-HD renderer closed.");
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing

static void add_instance_to_runs(gl3_hd_context *ctx, int file, bool clip) {
    hd_run *last = ctx->run_count > 0 ? &ctx->runs[ctx->run_count - 1] : NULL;
    if(last != NULL && last->clip == clip && (file < 0 || last->file < 0 || last->file == file)) {
        if(last->file < 0) {
            last->file = file;
        }
        last->count++;
        return;
    }
    if(ctx->run_count >= MAX_RUNS) {
        return; // cannot happen: at most one run per instance... but keep the arrays safe
    }
    hd_run *run = &ctx->runs[ctx->run_count++];
    run->start = ctx->instance_count;
    run->count = 1;
    run->file = file;
    run->clip = clip;
}

// Draws are clipped to the playfield in a widescreen view, except the background and the HUD.
static void add_to_segments(gl3_hd_context *ctx, bool clip) {
    const draw_segment *last = ctx->segment_count > 0 ? &ctx->segments[ctx->segment_count - 1] : NULL;
    if((last == NULL || last->clip != clip) && ctx->segment_count < MAX_SEGMENTS) {
        draw_segment *s = &ctx->segments[ctx->segment_count++];
        s->start = ctx->draw_count;
        s->clip = clip;
    }
    ctx->draw_count++;
}

static void reset_draws(gl3_hd_context *ctx) {
    ctx->instance_count = 0;
    ctx->run_count = 0;
    ctx->segment_count = 0;
    ctx->draw_count = 0;
    ctx->anchor = VIDEO_ANCHOR_PLAYFIELD;
    ctx->anchor_amount = 1.0f;
}

static void draw_surface(void *userdata, const surface *src_surface, irect *where, int remap_offset, int remap_rounds,
                         int palette_offset, int palette_limit, int opacity, unsigned int flip_mode,
                         unsigned int options) {
    gl3_hd_context *ctx = userdata;
    uint16_t tx, ty, tw, th;
    if(!atlas_get(ctx->atlas, src_surface, &tx, &ty, &tw, &th)) {
        return;
    }
    // Widescreen: HUD moves to its edge of the view, the playfield is clipped to 320x200.
    irect moved = *where;
    const irect *dst = &moved;
    const int edge = (int)((float)ctx->view_e * ctx->anchor_amount + 0.5f);
    if(ctx->anchor == VIDEO_ANCHOR_LEFT) {
        moved.x -= edge;
    } else if(ctx->anchor == VIDEO_ANCHOR_RIGHT) {
        moved.x += edge;
    }
    const bool clip = ctx->view_e > 0 && ctx->anchor == VIDEO_ANCHOR_PLAYFIELD && !ctx->drawing_background;
    if(clip && (dst->x < 0 || dst->x + dst->w > NATIVE_W)) {
        ctx->clipped_draws++;
    }
    add_to_segments(ctx, clip);
    const bool no_hd = (options & SPRITE_NO_HD) != 0;
    options &= ~(unsigned int)SPRITE_NO_HD;
    object_array_add(ctx->objects, dst->x, dst->y, dst->w, dst->h, tx, ty, tw, th, flip_mode, src_surface->transparent,
                     remap_offset, remap_rounds, palette_offset, palette_limit, opacity, options);

    // Framebuffer effects change what is under them: they reach the HD layer through hd_post.frag.
    if(ctx->classic_only || remap_rounds > 0 ||
       (options & (SPRITE_SHADOW | SPRITE_INDEX_ADD | SPRITE_TRANSLUCENT)) != 0) {
        return;
    }
    if(ctx->instance_count >= MAX_INSTANCES || ctx->run_count >= MAX_RUNS || dst->w <= 0 || dst->h <= 0) {
        return;
    }
    // The same image can be in several game files: prefer a texture array that is loaded already.
    const hd_pack_entry *entry = no_hd ? NULL : find_hd_art(ctx, src_surface);
    for(const hd_pack_entry *e = entry; e != NULL; e = hd_pack_find_next(ctx->pack, e)) {
        if(ctx->textures[e->file].albedo != 0) {
            entry = e;
            break;
        }
    }
    int file = -1;
    if(entry != NULL && use_texture(ctx, entry->file)) {
        file = entry->file;
    }

    hd_instance *in = &ctx->instances[ctx->instance_count];
    in->dst[0] = (GLfloat)dst->x;
    in->dst[1] = (GLfloat)dst->y;
    in->dst[2] = (GLfloat)dst->w;
    in->dst[3] = (GLfloat)dst->h;
    in->src[0] = tx;
    in->src[1] = ty;
    in->src[2] = tw;
    in->src[3] = th;
    if(file >= 0) {
        in->hd[0] = entry->x;
        in->hd[1] = entry->y;
        in->hd[2] = entry->w;
        in->hd[3] = entry->h;
        in->params[0] = entry->layer;
    } else {
        memset(in->hd, 0, sizeof(in->hd));
        in->params[0] = 0;
    }
    const bool mask = file >= 0 && entry->colormask && ctx->textures[file].mask != 0;
    const bool hud = ctx->anchor != VIDEO_ANCHOR_PLAYFIELD && !ctx->drawing_background;
    in->params[1] = (GLint)(flip_mode & (FLIP_HORIZONTAL | FLIP_VERTICAL)) | (mask ? 4 : 0) | (hud ? INSTANCE_HUD : 0) |
                    (file >= 0 && ctx->textures[file].normal != 0 ? INSTANCE_NORMAL : 0) |
                    (file >= 0 && ctx->textures[file].emissive != 0 ? INSTANCE_EMISSIVE : 0);
    in->params[2] = src_surface->transparent;
    in->params[3] = (GLint)options;
    in->pal[0] = palette_offset;
    in->pal[1] = palette_limit;
    in->pal[2] = remap_offset;
    in->pal[3] = opacity;
    add_instance_to_runs(ctx, file, clip);
    ctx->instance_count++;
}

// One parallax layer into the HD layer: moved against the screen shake by how far away it is, so that on screen it
// shakes by depth times the shake. The quad reaches BACKDROP_MARGIN units past the background on every side; the
// shader mirrors the art into that margin, as the widescreen view mirrors the background beside the playfield.
static void add_backdrop(gl3_hd_context *ctx, const surface *background, const hd_pack_parallax_layer *layer, float x,
                         unsigned int flip_mode) {
    uint16_t tx, ty, tw, th;
    if(ctx->instance_count >= MAX_INSTANCES || ctx->run_count >= MAX_RUNS ||
       !atlas_get(ctx->atlas, background, &tx, &ty, &tw, &th) || !use_texture(ctx, layer->art.file)) {
        return;
    }
    hd_instance *in = &ctx->instances[ctx->instance_count];
    in->dst[0] = x - BACKDROP_MARGIN + hd_parallax_shift(layer->depth, ctx->target_move_x);
    in->dst[1] = -BACKDROP_MARGIN + hd_parallax_shift(layer->depth, ctx->target_move_y);
    in->dst[2] = (GLfloat)background->render_w + 2 * BACKDROP_MARGIN;
    in->dst[3] = (GLfloat)background->render_h + 2 * BACKDROP_MARGIN;
    in->hd[0] = layer->art.x;
    in->hd[1] = layer->art.y;
    in->hd[2] = layer->art.w;
    in->hd[3] = layer->art.h;
    in->src[0] = tx;
    in->src[1] = ty;
    in->src[2] = tw;
    in->src[3] = th;
    in->params[0] = layer->art.layer;
    in->params[1] = (GLint)(flip_mode & (FLIP_HORIZONTAL | FLIP_VERTICAL)) | INSTANCE_BACKDROP |
                    (ctx->textures[layer->art.file].normal != 0 ? INSTANCE_NORMAL : 0) |
                    (ctx->textures[layer->art.file].emissive != 0 ? INSTANCE_EMISSIVE : 0);
    in->params[2] = background->transparent;
    in->params[3] = BACKDROP_MARGIN << 16;
    in->pal[0] = 0;
    in->pal[1] = 255;
    in->pal[2] = 0;
    in->pal[3] = 255;
    add_instance_to_runs(ctx, layer->art.file, false);
    ctx->instance_count++;
}

// The parallax layers of a background, if the pack has them and parallax is on.
static int find_parallax(gl3_hd_context *ctx, const surface *background, const hd_pack_parallax_layer **layers) {
    if(ctx->pack == NULL || !hd_pack_configured_parallax() || hd_pack_parallax_count(ctx->pack) == 0 ||
       background->data == NULL) {
        return 0;
    }
    if(ctx->background_guid != background->guid) {
        ctx->background_guid = background->guid;
        ctx->background_original = original_fingerprint(background, &ctx->background_fingerprint);
    }
    return ctx->background_original ? hd_pack_find_parallax(ctx->pack, ctx->background_fingerprint, layers) : 0;
}

// The scene background; in a widescreen view also mirrored into the areas beside the playfield.
static void draw_background(void *userdata, const surface *background) {
    gl3_hd_context *ctx = userdata;
    irect r = irect_create(0, 0, background->render_w, background->render_h);
    const hd_pack_parallax_layer *layers = NULL;
    const int layer_count = find_parallax(ctx, background, &layers);
    for(int i = 0; i < layer_count; i++) {
        // The mirrored copies first: the margins of the middle one mirror its art too, and go over them seamlessly
        if(ctx->view_e > 0) {
            add_backdrop(ctx, background, &layers[i], (float)-background->render_w, FLIP_HORIZONTAL);
            add_backdrop(ctx, background, &layers[i], (float)background->render_w, FLIP_HORIZONTAL);
        }
        add_backdrop(ctx, background, &layers[i], 0.0f, 0);
    }
    ctx->classic_only = layer_count > 0;
    ctx->drawing_background = true;
    draw_surface(ctx, background, &r, 0, 0, 0, 255, 255, 0, 0);
    if(ctx->view_e > 0) {
        r.x = -background->render_w;
        draw_surface(ctx, background, &r, 0, 0, 0, 255, 255, FLIP_HORIZONTAL, 0);
        r.x = background->render_w;
        draw_surface(ctx, background, &r, 0, 0, 0, 255, 255, FLIP_HORIZONTAL, 0);
    }
    ctx->drawing_background = false;
    ctx->classic_only = false;
}

static uint64_t last_present(void *userdata) {
    const gl3_hd_context *ctx = userdata;
    return ctx->last_present;
}

static void set_anchor(void *userdata, video_anchor anchor, float amount) {
    gl3_hd_context *ctx = userdata;
    ctx->anchor = anchor;
    ctx->anchor_amount = clampf(amount, 0.0f, 1.0f);
}

static void move_target(void *userdata, int x, int y) {
    gl3_hd_context *ctx = userdata;
    ctx->target_move_x = (float)x;
    ctx->target_move_y = (float)y;
}

static void move_target_smooth(void *userdata, float x, float y) {
    gl3_hd_context *ctx = userdata;
    ctx->target_move_x = x;
    ctx->target_move_y = y;
}

static void draw_particles(void *userdata, const video_particle *particles, int count) {
    gl3_hd_context *ctx = userdata;
    count = min2(count, MAX_PARTICLES - ctx->fx_count);
    if(count > 0) {
        memcpy(&ctx->fx[ctx->fx_count], particles, (size_t)count * sizeof(video_particle));
        ctx->fx_count += count;
    }
}

// A soft contact shadow: an instance of the HD layer only (the classic image has no shadow there), so that what is
// drawn after it covers it.
static void draw_hud(void *userdata, const video_hud *hud) {
    gl3_hd_context *ctx = userdata;
    const int count = hud->count < VIDEO_HUD_MAX_ITEMS ? hud->count : VIDEO_HUD_MAX_ITEMS;
    memcpy(ctx->hud_items, hud->items, sizeof(video_hud_item) * (size_t)count);
    ctx->hud_count = count;
    ctx->hud_font = hud->font;
}

static void draw_soft_shadow(void *userdata, float x, float y, float half_w, float strength) {
    gl3_hd_context *ctx = userdata;
    if(ctx->instance_count >= MAX_INSTANCES || ctx->run_count >= MAX_RUNS || half_w <= 0.0f || strength <= 0.0f) {
        return;
    }
    const float half_h = half_w * SOFT_SHADOW_FLATNESS;
    hd_instance *in = &ctx->instances[ctx->instance_count];
    memset(in, 0, sizeof(hd_instance));
    in->dst[0] = x - half_w;
    in->dst[1] = y - half_h;
    in->dst[2] = 2.0f * half_w;
    in->dst[3] = 2.0f * half_h;
    in->hd[0] = clampf(strength, 0.0f, 1.0f);
    in->params[1] = INSTANCE_SOFT_SHADOW;
    in->params[2] = -1;
    in->pal[1] = 255;
    in->pal[3] = 255;
    const bool clip = ctx->view_e > 0 && ctx->anchor == VIDEO_ANCHOR_PLAYFIELD;
    add_instance_to_runs(ctx, -1, clip);
    ctx->instance_count++;
}

static void set_lighting(void *userdata, const video_lighting *lighting) {
    gl3_hd_context *ctx = userdata;
    ctx->lighting = *lighting;
    ctx->lighting.light_count = clamp(ctx->lighting.light_count, 0, VIDEO_MAX_LIGHTS);
    ctx->lighting_set = true;
}

static void render_prepare(void *userdata, const unsigned framebuffer_options) {
    gl3_hd_context *ctx = userdata;
    const bool wide = (framebuffer_options & FBUFOPT_WIDE) != 0 && hd_pack_configured_widescreen() && ctx->aspect == 0;
    set_view_extension(ctx, wide ? wide_extension(ctx) : 0);
    object_array_prepare(ctx->objects);
    reset_draws(ctx);
    ctx->fx_count = 0;
    ctx->hud_count = 0;
    ctx->lighting_set = false;
    activate_program(ctx->rgba_prog_id);
    bind_uniform_1u(ctx->rgba_prog_id, "framebuffer_options", framebuffer_options);
}

// Same as the classic renderer.
static inline void video_set_blend_mode(gl3_hd_context *ctx, object_array_blend_mode request_mode) {
    if(ctx->current_blend_mode == request_mode) {
        return;
    }
    if(request_mode == MODE_SET) {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    } else if(request_mode == MODE_ADD) {
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    } else if(request_mode == MODE_REMAP) {
        glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE);
    } else if(request_mode == MODE_SPRITE_SHADOW) {
        glColorMask(GL_FALSE, GL_TRUE, GL_FALSE, GL_FALSE);
        glEnable(GL_BLEND);
        glBlendEquation(GL_MAX);
    } else if(request_mode == MODE_TRANSLUCENT) {
        glColorMask(GL_FALSE, GL_TRUE, GL_TRUE, GL_TRUE);
    } else {
        assert(!"invalid blend mode");
        return;
    }
    if(request_mode != MODE_SPRITE_SHADOW) {
        glDisable(GL_BLEND);
    }
    ctx->current_blend_mode = request_mode;
}

static void capture_screenshot(gl3_hd_context *ctx) {
    irect r = irect_create(0, 0, ctx->screen_w, ctx->screen_h);
    unsigned char *buffer = omf_malloc(r.w * r.h * 3);
    glReadPixels(r.x, r.y, r.w, r.h, GL_RGB, GL_UNSIGNED_BYTE, buffer);
    ctx->screenshot_cb(&r, buffer, true);
    omf_free(buffer);
}

// The game's area in the window (4:3, the widescreen view, or stretched), without screen shake.
static irect game_viewport(const gl3_hd_context *ctx) {
    irect viewport = irect_create(0, 0, ctx->viewport_w, ctx->viewport_h);
    if(ctx->aspect == 0) {
        const irect window = viewport;
        if(ctx->view_e > 0) {
            find_resolution_for_aspect_ratio(&viewport, &window, (unsigned)view_w(ctx), VIEW_UNITS_H);
        } else {
            find_resolution_for_aspect_ratio(&viewport, &window, 4, 3);
        }
    }
    return viewport;
}

// Same as the classic renderer: the viewport, moved for screen shakes.
static inline void set_screen_viewport(const gl3_hd_context *ctx) {
    irect viewport = game_viewport(ctx);
    float move_ratio = viewport.w / view_w(ctx);
    viewport.x += ctx->target_move_x * move_ratio;
    viewport.y += ctx->target_move_y * move_ratio;
    glViewport(viewport.x, viewport.y, viewport.w, viewport.h);
}

static inline void flush_palettes(gl3_hd_context *ctx) {
    vga_index first, last;
    vga_palette *pal;
    if(vga_state_is_palette_dirty(&pal, &first, &last)) {
        gl_palette_update(ctx->palette, pal, first, last);
        memcpy(&ctx->live_palette, pal, sizeof(vga_palette));
        vga_state_mark_palette_flushed();
    }
    const vga_palette *base = vga_state_get_base_palette();
    if(!ctx->base_uploaded || memcmp(base, &ctx->base_copy, sizeof(vga_palette)) != 0) {
        memcpy(&ctx->base_copy, base, sizeof(vga_palette));
        gl_palette_update(ctx->base_palette, base, 0, VGA_PALETTE_SIZE - 1);
        ctx->base_uploaded = true;
    }
}

static inline void flush_remaps(gl3_hd_context *ctx) {
    vga_remap_tables *tables;
    if(vga_state_is_remap_dirty(&tables)) {
        remaps_update(ctx->remaps, tables);
        vga_state_mark_remaps_flushed();
    }
}

// Classic pass: indexed sprites into the paletted framebuffer.
static inline void finish_offscreen(gl3_hd_context *ctx) {
    object_array_finish(ctx->objects);
    object_array_bind(ctx->objects);
    const int fb_w = view_w(ctx) * ctx->fb_scale;
    const int fb_h = NATIVE_H * ctx->fb_scale;
    glViewport(0, 0, fb_w, fb_h);
    glScissor(ctx->view_e * ctx->fb_scale, 0, NATIVE_W * ctx->fb_scale, fb_h);
    activate_program(ctx->palette_prog_id);
    render_target_activate(ctx->paletted_target);
    for(int i = 0; i < ctx->segment_count; i++) {
        const int end = i + 1 < ctx->segment_count ? ctx->segments[i + 1].start : ctx->draw_count;
        if(ctx->segments[i].clip) {
            glEnable(GL_SCISSOR_TEST);
        }
        object_array_batch batch;
        object_array_begin_at(ctx->objects, &batch, ctx->segments[i].start);
        object_array_blend_mode mode;
        while(object_array_get_batch_until(ctx->objects, &batch, &mode, end)) {
            video_set_blend_mode(ctx, mode);
            object_array_draw(ctx->objects, &batch);
        }
        glDisable(GL_SCISSOR_TEST);
    }
}

static void finish_debug_atlas(gl3_hd_context *ctx) {
    video_set_blend_mode(ctx, MODE_SET);
    render_target_deactivate();
    set_screen_viewport(ctx);
    activate_program(ctx->debug_atlas_prog_id);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
}

// The classic image and the plain (live palette only) image.
static void resolve_classic(gl3_hd_context *ctx) {
    video_set_blend_mode(ctx, MODE_SET);
    glViewport(0, 0, view_w(ctx) * ctx->fb_scale, NATIVE_H * ctx->fb_scale);
    render_target_activate(ctx->classic_target);
    activate_program(ctx->rgba_prog_id);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);

    render_target_activate(ctx->plain_target);
    activate_program(ctx->plain_prog_id);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
}

static void update_hd_target(gl3_hd_context *ctx) {
    const irect view = game_viewport(ctx);
    int h = view.h;
    int w = view.w;
    const int forced = hd_pack_configured_render_height();
    if(forced > 0 && view.h > 0) {
        h = forced;
        w = (int)((float)forced * (float)view.w / (float)view.h + 0.5f);
    }
    w = max2(w, 1);
    h = max2(h, 1);
    if(ctx->hd_target == NULL || w != ctx->hd_w || h != ctx->hd_h) {
        render_target_free(&ctx->hd_target);
        ctx->hd_target = render_target_create(TEX_UNIT_HD_LAYER, w, h, GL_RGBA8, GL_RGBA, GL_LINEAR);
        ctx->hd_w = w;
        ctx->hd_h = h;
        log_info("HD renderer: HD layer is %dx%d", w, h);
    }
}

// HD pass: the HD layer at output resolution.
static void draw_hd_layer(gl3_hd_context *ctx) {
    update_hd_target(ctx);
    render_target_activate(ctx->hd_target);
    glViewport(0, 0, ctx->hd_w, ctx->hd_h);
    glClearColor(0.0, 0.0, 0.0, 0.0);
    glClear(GL_COLOR_BUFFER_BIT);
    glClearColor(0.0, 0.0, 0.0, 1.0);
    if(ctx->instance_count == 0) {
        return;
    }

    vao_use(ctx->instance_vao);
    bindings_bind_vbo(ctx->instance_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(ctx->instances), NULL, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(ctx->instance_count * sizeof(hd_instance)), ctx->instances);

    activate_program(ctx->sprite_prog_id);
    const GLfloat units_to_px = (GLfloat)ctx->hd_w / (GLfloat)view_w(ctx);
    bind_uniform_2f(ctx->sprite_prog_id, "scale", units_to_px, (GLfloat)ctx->hd_h / NATIVE_H);
    const int clip_x0 = (int)((GLfloat)ctx->view_e * units_to_px + 0.5f);
    const int clip_x1 = (int)((GLfloat)(ctx->view_e + NATIVE_W) * units_to_px + 0.5f);
    glScissor(clip_x0, 0, clip_x1 - clip_x0, ctx->hd_h);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_SRC1_COLOR);
    for(int i = 0; i < ctx->run_count; i++) {
        const hd_run *run = &ctx->runs[i];
        const hd_texture *t = run->file >= 0 ? &ctx->textures[run->file] : NULL;
        bind_array(TEX_UNIT_HD_ALBEDO, t != NULL ? t->albedo : ctx->empty_array);
        bind_array(TEX_UNIT_HD_MASK, t != NULL && t->mask != 0 ? t->mask : ctx->empty_array);
        GLint page = glGetUniformLocation(ctx->sprite_prog_id, "hd_page");
        glUniform1f(page, t != NULL ? (GLfloat)t->size : 1.0f);
        set_instance_layout((size_t)run->start);
        if(run->clip) {
            glEnable(GL_SCISSOR_TEST);
        }
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, run->count);
        glDisable(GL_SCISSOR_TEST);
    }
    glDisable(GL_BLEND);
}

// Particle pass: the particle layer, at the HD layer's size. Clipped to the playfield, like the game objects.
static void draw_fx_layer(gl3_hd_context *ctx) {
    ctx->fx_drawn = false;
    if(ctx->fx_count == 0) {
        return;
    }
    if(ctx->fx_target == NULL || ctx->fx_w != ctx->hd_w || ctx->fx_h != ctx->hd_h) {
        render_target_free(&ctx->fx_target);
        // Half floats: overlapping light may add up past white before it is put over the image
        ctx->fx_target = render_target_create(TEX_UNIT_FX, ctx->hd_w, ctx->hd_h, GL_RGBA16F, GL_RGBA, GL_LINEAR);
        ctx->fx_w = ctx->hd_w;
        ctx->fx_h = ctx->hd_h;
    }
    render_target_activate(ctx->fx_target);
    glViewport(0, 0, ctx->hd_w, ctx->hd_h);
    glClearColor(0.0, 0.0, 0.0, 0.0);
    glClear(GL_COLOR_BUFFER_BIT);
    glClearColor(0.0, 0.0, 0.0, 1.0);

    vao_use(ctx->fx_vao);
    bindings_bind_vbo(ctx->fx_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(ctx->fx), NULL, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(ctx->fx_count * sizeof(video_particle)), ctx->fx);

    activate_program(ctx->fx_prog_id);
    const GLfloat units_to_px = (GLfloat)ctx->hd_w / (GLfloat)view_w(ctx);
    const int clip_x0 = (int)((GLfloat)ctx->view_e * units_to_px + 0.5f);
    const int clip_x1 = (int)((GLfloat)(ctx->view_e + NATIVE_W) * units_to_px + 0.5f);
    glScissor(clip_x0, 0, clip_x1 - clip_x0, ctx->hd_h);
    glEnable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, ctx->fx_count);
    glDisable(GL_BLEND);
    glDisable(GL_SCISSOR_TEST);
    ctx->fx_drawn = true;
}

// Material pass: the sprites of the HD layer once more, into the material layer (normal, emissive, lit).
static void draw_material_layer(gl3_hd_context *ctx) {
    if(ctx->material_target == NULL || ctx->scene_w != ctx->hd_w || ctx->scene_h != ctx->hd_h) {
        render_target_free(&ctx->material_target);
        ctx->material_target =
            render_target_create(TEX_UNIT_MATERIAL, ctx->hd_w, ctx->hd_h, GL_RGBA8, GL_RGBA, GL_LINEAR);
    }
    render_target_activate(ctx->material_target);
    glViewport(0, 0, ctx->hd_w, ctx->hd_h);
    glClearColor(0.5, 0.5, 0.0, 1.0);
    glClear(GL_COLOR_BUFFER_BIT);
    glClearColor(0.0, 0.0, 0.0, 1.0);
    if(ctx->instance_count == 0) {
        return;
    }
    // The instances are in the buffer already (draw_hd_layer)
    vao_use(ctx->instance_vao);
    bindings_bind_vbo(ctx->instance_vbo);
    activate_program(ctx->sprite_prog_id);
    bind_uniform_1i(ctx->sprite_prog_id, "pass_mode", 1);
    const GLfloat units_to_px = (GLfloat)ctx->hd_w / (GLfloat)view_w(ctx);
    bind_uniform_2f(ctx->sprite_prog_id, "scale", units_to_px, (GLfloat)ctx->hd_h / NATIVE_H);
    const int clip_x0 = (int)((GLfloat)ctx->view_e * units_to_px + 0.5f);
    const int clip_x1 = (int)((GLfloat)(ctx->view_e + NATIVE_W) * units_to_px + 0.5f);
    glScissor(clip_x0, 0, clip_x1 - clip_x0, ctx->hd_h);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_SRC1_COLOR);
    for(int i = 0; i < ctx->run_count; i++) {
        const hd_run *run = &ctx->runs[i];
        const hd_texture *t = run->file >= 0 ? &ctx->textures[run->file] : NULL;
        bind_array(TEX_UNIT_HD_ALBEDO, t != NULL ? t->albedo : ctx->empty_array);
        bind_array(TEX_UNIT_HD_NORMAL, t != NULL && t->normal != 0 ? t->normal : ctx->empty_array);
        bind_array(TEX_UNIT_HD_EMISSIVE, t != NULL && t->emissive != 0 ? t->emissive : ctx->empty_array);
        GLint page = glGetUniformLocation(ctx->sprite_prog_id, "hd_page");
        glUniform1f(page, t != NULL ? (GLfloat)t->size : 1.0f);
        set_instance_layout((size_t)run->start);
        if(run->clip) {
            glEnable(GL_SCISSOR_TEST);
        }
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, run->count);
        glDisable(GL_SCISSOR_TEST);
    }
    glDisable(GL_BLEND);
    bind_uniform_1i(ctx->sprite_prog_id, "pass_mode", 0);
}

// The lit picture, into the half-float scene image at the HD layer's size.
static void draw_scene(gl3_hd_context *ctx) {
    if(ctx->scene_target == NULL || ctx->scene_w != ctx->hd_w || ctx->scene_h != ctx->hd_h) {
        render_target_free(&ctx->scene_target);
        ctx->scene_target = render_target_create(TEX_UNIT_SCENE, ctx->hd_w, ctx->hd_h, GL_RGBA16F, GL_RGBA, GL_LINEAR);
        ctx->scene_w = ctx->hd_w;
        ctx->scene_h = ctx->hd_h;
    }
    const video_lighting *l = &ctx->lighting;
    render_target_activate(ctx->scene_target);
    glViewport(0, 0, ctx->hd_w, ctx->hd_h);
    activate_program(ctx->scene_prog_id);
    const GLuint p = ctx->scene_prog_id;
    bind_uniform_1i(p, "has_fx", ctx->fx_drawn ? 1 : 0);
    bind_uniform_1i(p, "lit", l->lit ? 1 : 0);
    glUniform3fv(glGetUniformLocation(p, "ambient_top"), 1, l->ambient_top);
    glUniform3fv(glGetUniformLocation(p, "ambient_bottom"), 1, l->ambient_bottom);
    glUniform3fv(glGetUniformLocation(p, "key_dir"), 1, l->key_dir);
    glUniform1f(glGetUniformLocation(p, "key_strength"), l->key_strength);
    glUniform1f(glGetUniformLocation(p, "emissive_gain"), l->emissive);
    glUniform1f(glGetUniformLocation(p, "view_w"), (GLfloat)view_w(ctx));
    glUniform1f(glGetUniformLocation(p, "view_e"), (GLfloat)ctx->view_e);
    GLfloat pos[VIDEO_MAX_LIGHTS * 4];
    GLfloat col[VIDEO_MAX_LIGHTS * 3];
    for(int i = 0; i < l->light_count; i++) {
        const video_light *light = &l->lights[i];
        pos[i * 4 + 0] = light->x;
        pos[i * 4 + 1] = light->y;
        pos[i * 4 + 2] = fmaxf(light->radius, 1.0f);
        pos[i * 4 + 3] = fmaxf(light->height, 1.0f);
        col[i * 3 + 0] = light->r;
        col[i * 3 + 1] = light->g;
        col[i * 3 + 2] = light->b;
    }
    bind_uniform_1i(p, "light_count", l->light_count);
    if(l->light_count > 0) {
        glUniform4fv(glGetUniformLocation(p, "light_pos"), l->light_count, pos);
        glUniform3fv(glGetUniformLocation(p, "light_col"), l->light_count, col);
    }
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
}

// Bloom: the scene image halved BLOOM_LEVELS times (keeping only light brighter than white), then added back up.
static void draw_bloom(gl3_hd_context *ctx) {
    int w = ctx->hd_w, h = ctx->hd_h;
    for(int i = 0; i < BLOOM_LEVELS; i++) {
        w = max2(w / 2, 1);
        h = max2(h / 2, 1);
        if(ctx->bloom_targets[i] == NULL || ctx->bloom_w[i] != w || ctx->bloom_h[i] != h) {
            render_target_free(&ctx->bloom_targets[i]);
            ctx->bloom_targets[i] = render_target_create(TEX_UNIT_BLOOM, w, h, GL_RGBA16F, GL_RGBA, GL_LINEAR);
            ctx->bloom_w[i] = w;
            ctx->bloom_h[i] = h;
        }
    }
    activate_program(ctx->bloom_down_prog_id);
    for(int i = 0; i < BLOOM_LEVELS; i++) {
        const int src_w = i == 0 ? ctx->hd_w : ctx->bloom_w[i - 1];
        const int src_h = i == 0 ? ctx->hd_h : ctx->bloom_h[i - 1];
        render_target_bind(i == 0 ? ctx->scene_target : ctx->bloom_targets[i - 1]);
        render_target_activate(ctx->bloom_targets[i]);
        glViewport(0, 0, ctx->bloom_w[i], ctx->bloom_h[i]);
        bind_uniform_1i(ctx->bloom_down_prog_id, "src", i == 0 ? TEX_UNIT_SCENE : TEX_UNIT_BLOOM);
        bind_uniform_1i(ctx->bloom_down_prog_id, "first", i == 0 ? 1 : 0);
        bind_uniform_2f(ctx->bloom_down_prog_id, "texel", 1.0f / (GLfloat)src_w, 1.0f / (GLfloat)src_h);
        glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
    }
    activate_program(ctx->bloom_up_prog_id);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE);
    for(int i = BLOOM_LEVELS - 1; i > 0; i--) {
        render_target_bind(ctx->bloom_targets[i]);
        render_target_activate(ctx->bloom_targets[i - 1]);
        glViewport(0, 0, ctx->bloom_w[i - 1], ctx->bloom_h[i - 1]);
        bind_uniform_1i(ctx->bloom_up_prog_id, "src", TEX_UNIT_BLOOM);
        bind_uniform_2f(ctx->bloom_up_prog_id, "texel", 1.0f / (GLfloat)ctx->bloom_w[i],
                        1.0f / (GLfloat)ctx->bloom_h[i]);
        glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
    }
    glDisable(GL_BLEND);
}

static void finish_lit_onscreen(gl3_hd_context *ctx) {
    render_target_deactivate();
    set_screen_viewport(ctx);
    if(ctx->bloom_targets[0] != NULL) {
        render_target_bind(ctx->bloom_targets[0]);
    }
    activate_program(ctx->final_prog_id);
    glUniform1f(glGetUniformLocation(ctx->final_prog_id, "bloom_strength"),
                ctx->bloom_targets[0] != NULL ? ctx->lighting.bloom : 0.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
}

static void finish_onscreen(gl3_hd_context *ctx) {
    render_target_deactivate();
    set_screen_viewport(ctx);
    activate_program(ctx->post_prog_id);
    bind_uniform_1i(ctx->post_prog_id, "has_fx", ctx->fx_drawn ? 1 : 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
}

// ---------------------------------------------------------------------------------------------------------------
// HD HUD

// The classic HUD's colours of a role: top, middle, bottom (progressbar.c, score.c, arena.c).
static const uint8_t hud_palette_colors[VIDEO_HUD_COLOR_COUNT][3] = {
    {0xB9, 0xB9, 0xBE}, // frame: light top left, dark bottom right
    {0xF9, 0xF9, 0xF9}, // back
    {0xBE, 0xBE, 0xBE}, // back, flashing
    {0xB7, 0xF6, 0xB4}, // health
    {0xE2, 0xF8, 0xE0}, // endurance
    {0xB7, 0xB7, 0xB7}, // trail: made lighter below
    {0xE7, 0xE7, 0xE7}, // text
    {0xF8, 0xF8, 0xF8}, // text shadow
};

static float color_level(const vga_color *c) {
    return 0.299f * (float)c->r + 0.587f * (float)c->g + 0.114f * (float)c->b;
}

// How bright the palette shows a colour now against the base palette: fades dim the theme's colours as well.
static float hud_fade(const gl3_hd_context *ctx, uint8_t index) {
    const vga_palette *base = vga_state_get_base_palette();
    const float base_level = color_level(&base->colors[index]);
    if(base_level <= 0.0f) {
        return 1.0f;
    }
    return clampf(color_level(&ctx->live_palette.colors[index]) / base_level, 0.0f, 1.5f);
}

// Premultiplied colours of a role, from the pack's theme or the palette as shown.
static void hud_role_colors(const gl3_hd_context *ctx, int role, GLfloat out[3][4]) {
    const hd_pack_hud_theme *theme = hd_pack_hud_theme_of(ctx->pack);
    const float fade = hud_fade(ctx, hud_palette_colors[role][0]);
    for(int i = 0; i < 3; i++) {
        float r, g, b, a = 1.0f;
        if(theme != NULL && theme->set[role]) {
            r = theme->rgba[role][i][0] / 255.0f * fade;
            g = theme->rgba[role][i][1] / 255.0f * fade;
            b = theme->rgba[role][i][2] / 255.0f * fade;
            a = theme->rgba[role][i][3] / 255.0f;
        } else {
            const vga_color *pc = &ctx->live_palette.colors[hud_palette_colors[role][i]];
            r = pc->r / 255.0f;
            g = pc->g / 255.0f;
            b = pc->b / 255.0f;
            if(role == VIDEO_HUD_TRAIL) {
                // Halfway to white, as bright as the palette is now
                r = r + (fade - r) * 0.5f;
                g = g + (fade - g) * 0.5f;
                b = b + (fade - b) * 0.5f;
                a = 0.9f;
            }
        }
        out[i][0] = clampf(r, 0.0f, 1.0f) * a;
        out[i][1] = clampf(g, 0.0f, 1.0f) * a;
        out[i][2] = clampf(b, 0.0f, 1.0f) * a;
        out[i][3] = a;
    }
}

static void upload_hud_font(gl3_hd_context *ctx) {
    const video_hud_font *font = ctx->hud_font;
    if(font == NULL || font->texels == NULL || font->id == ctx->hud_font_id) {
        return;
    }
    if(ctx->hud_font_tex != 0) {
        texture_free(TEX_UNIT_HUD_FONT, ctx->hud_font_tex);
    }
    ctx->hud_font_tex =
        texture_create(TEX_UNIT_HUD_FONT, font->atlas_w, font->atlas_h, GL_R8, GL_RED, GL_UNSIGNED_BYTE, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    texture_update(TEX_UNIT_HUD_FONT, ctx->hud_font_tex, 0, 0, font->atlas_w, font->atlas_h, GL_RED, GL_UNSIGNED_BYTE,
                   font->texels);
    ctx->hud_font_id = font->id;
    ctx->hud_font_size[0] = (GLfloat)font->atlas_w;
    ctx->hud_font_size[1] = (GLfloat)font->atlas_h;
}

static void set_quad(hud_quad *q, float x, float y, float w, float h, const GLfloat top[4], const GLfloat bottom[4]) {
    q->rect[0] = x;
    q->rect[1] = y;
    q->rect[2] = w;
    q->rect[3] = h;
    memset(q->uv, 0, sizeof(q->uv));
    memcpy(q->top, top, sizeof(q->top));
    memcpy(q->bottom, bottom, sizeof(q->bottom));
    memset(q->params, 0, sizeof(q->params));
}

static int build_hud_quads(gl3_hd_context *ctx) {
    GLfloat colors[VIDEO_HUD_COLOR_COUNT][3][4];
    for(int role = 0; role < VIDEO_HUD_COLOR_COUNT; role++) {
        hud_role_colors(ctx, role, colors[role]);
    }
    const hd_pack_hud_theme *theme = hd_pack_hud_theme_of(ctx->pack);
    const float outline_px = theme != NULL && theme->outline >= 0.0f ? theme->outline : HUD_OUTLINE_DEFAULT;
    const video_hud_font *font = ctx->hud_font_tex != 0 ? ctx->hud_font : NULL;
    int n = 0;
    for(int i = 0; i < ctx->hud_count && n + 2 <= MAX_HUD_QUADS; i++) {
        const video_hud_item *item = &ctx->hud_items[i];
        GLfloat custom[3][4];
        if(item->color == VIDEO_HUD_CUSTOM) {
            const float a = item->rgba[3] / 255.0f;
            for(int j = 0; j < 3; j++) {
                for(int k = 0; k < 3; k++) {
                    custom[j][k] = item->rgba[k] / 255.0f * a; // premultiplied
                }
                custom[j][3] = a;
            }
        } else if(item->color >= VIDEO_HUD_COLOR_COUNT) {
            continue;
        }
        float x = item->x;
        const float edge = (float)ctx->view_e * clampf(item->anchor_amount, 0.0f, 1.0f);
        if(item->anchor == VIDEO_ANCHOR_LEFT) {
            x -= edge;
        } else if(item->anchor == VIDEO_ANCHOR_RIGHT) {
            x += edge;
        }
        GLfloat(*c)[4] = item->color == VIDEO_HUD_CUSTOM ? custom : colors[item->color];
        const float alpha = clampf(item->alpha, 0.0f, 1.0f);
        if(item->kind == VIDEO_HUD_GLYPH) {
            if(font == NULL || item->glyph >= font->count) {
                continue;
            }
            // The cell with its border of distance field: a font pixel is a unit here
            const float pad = (float)font->pad * item->w / (float)font->glyph_w;
            hud_quad *q = &ctx->hud_quads[n++];
            GLfloat fill[4], rim[4];
            for(int k = 0; k < 4; k++) {
                fill[k] = c[1][k] * alpha;
                rim[k] = colors[VIDEO_HUD_TEXT_SHADOW][1][k] * alpha;
            }
            set_quad(q, x - pad, item->y - pad, item->w + 2 * pad, item->h + 2 * pad, fill, rim);
            q->uv[0] = (GLfloat)((item->glyph % font->cols) * font->cell_w);
            q->uv[1] = (GLfloat)((item->glyph / font->cols) * font->cell_h);
            q->uv[2] = (GLfloat)font->cell_w;
            q->uv[3] = (GLfloat)font->cell_h;
            q->params[0] = 1.0f;
            q->params[1] = outline_px * (GLfloat)font->scale;
            q->params[2] = font->spread;
        } else {
            // Two halves: top to middle colour, then middle to bottom
            GLfloat cc[3][4];
            for(int j = 0; j < 3; j++) {
                for(int k = 0; k < 4; k++) {
                    cc[j][k] = c[j][k] * alpha;
                }
            }
            const float half = item->h * 0.5f;
            set_quad(&ctx->hud_quads[n++], x, item->y, item->w, half, cc[0], cc[1]);
            set_quad(&ctx->hud_quads[n++], x, item->y + half, item->w, item->h - half, cc[1], cc[2]);
        }
    }
    return n;
}

// The HUD over the finished picture: in the game's viewport without screen shake, in screen resolution.
static void draw_hud_layer(gl3_hd_context *ctx) {
    if(ctx->hud_count == 0) {
        return;
    }
    upload_hud_font(ctx);
    const int count = build_hud_quads(ctx);
    if(count == 0) {
        return;
    }
    render_target_deactivate();
    const irect viewport = game_viewport(ctx);
    glViewport(viewport.x, viewport.y, viewport.w, viewport.h);
    vao_use(ctx->hud_vao);
    bindings_bind_vbo(ctx->hud_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(ctx->hud_quads), NULL, GL_STREAM_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(count * sizeof(hud_quad)), ctx->hud_quads);
    activate_program(ctx->hud_prog_id);
    if(ctx->hud_font_tex != 0) {
        bindings_bind_tex(TEX_UNIT_HUD_FONT, ctx->hud_font_tex);
        bind_uniform_2f(ctx->hud_prog_id, "font_size", ctx->hud_font_size[0], ctx->hud_font_size[1]);
    }
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, count);
    glDisable(GL_BLEND);
}

static void render_finish(void *userdata) {
    gl3_hd_context *ctx = userdata;
    ctx->frame++;
    flush_palettes(ctx);
    flush_remaps(ctx);
    finish_offscreen(ctx);
    if(ctx->draw_atlas) {
        finish_debug_atlas(ctx);
    } else {
        resolve_classic(ctx);
        draw_hd_layer(ctx);
        draw_fx_layer(ctx);
        if(ctx->lighting_set && (ctx->lighting.lit || ctx->lighting.bloom > 0.0f)) {
            if(ctx->lighting.lit) {
                draw_material_layer(ctx);
            }
            draw_scene(ctx);
            if(ctx->lighting.bloom > 0.0f) {
                draw_bloom(ctx);
            }
            finish_lit_onscreen(ctx);
        } else {
            finish_onscreen(ctx);
        }
        draw_hud_layer(ctx);
    }

    if(ctx->screenshot_cb) {
        capture_screenshot(ctx);
        ctx->screenshot_cb = NULL;
    }
    SDL_GL_SwapWindow(ctx->window);
    ctx->last_present = SDL_GetPerformanceCounter();

    if(ctx->framerate_limit != 0) {
        pace_frame(ctx);
    }
    if(ctx->frame % 60 == 0) {
        free_idle_textures(ctx);
    }
}

// Offscreen captures (newsroom screencaps) read palette indexes: the classic pass only.
static void render_area_prepare(void *userdata, const irect *area) {
    gl3_hd_context *ctx = userdata;
    set_view_extension(ctx, 0); // captures are 320x200
    object_array_prepare(ctx->objects);
    reset_draws(ctx);
    ctx->culling_area = *area;
}

static void render_area_finish(void *userdata, surface *dst) {
    gl3_hd_context *ctx = userdata;
    finish_offscreen(ctx);
    reset_draws(ctx);

    const irect *area = &ctx->culling_area;
    const int x0 = clamp(area->x, 0, NATIVE_W);
    const int y0 = clamp(area->y, 0, NATIVE_H);
    const int x1 = clamp(area->x + area->w, 0, NATIVE_W);
    const int y1 = clamp(area->y + area->h, 0, NATIVE_H);
    const int scale = ctx->fb_scale;
    const irect r = irect_create(x0 * scale, y0 * scale, (x1 - x0) * scale, (y1 - y0) * scale);
    uint16_t *buffer = omf_calloc(r.w * r.h, sizeof(uint16_t));
    glReadPixels(r.x, r.y, r.w, r.h, GL_RED, GL_UNSIGNED_SHORT, buffer);
    surface_create_from_flip_scale(dst, r.w, r.h, buffer, 1023.0f / 65535.0f);
    omf_free(buffer);
}

static void capture_screen(void *userdata, video_screenshot_signal screenshot_cb) {
    gl3_hd_context *ctx = userdata;
    ctx->screenshot_cb = screenshot_cb;
}

static void signal_scene_change(void *userdata) {
    gl3_hd_context *ctx = userdata;
    atlas_reset(ctx->atlas);
    hashmap_clear(&ctx->hd_by_guid);
}

static void signal_draw_atlas(void *userdata, bool toggle) {
    gl3_hd_context *ctx = userdata;
    ctx->draw_atlas = toggle;
}

static void clear_sprite_cache(void *userdata) {
    gl3_hd_context *ctx = userdata;
    atlas_clear(ctx->atlas);
}

static void renderer_create(renderer *r) {
    r->ctx = omf_calloc(1, sizeof(gl3_hd_context));
}

static void renderer_destroy(renderer *r) {
    omf_free(r->ctx);
}

void gl3_hd_renderer_set_callbacks(renderer *r) {
    r->get_availability = get_availability;
    r->get_description = get_description;
    r->get_name = get_name;

    r->create = renderer_create;
    r->destroy = renderer_destroy;

    r->setup_context = setup_context;
    r->get_context_state = get_context_state;
    r->reset_context_with = reset_context_with;
    r->reset_context = reset_context;
    r->close_context = close_context;

    r->draw_surface = draw_surface;
    r->move_target = move_target;
    r->render_prepare = render_prepare;
    r->render_finish = render_finish;
    r->render_area_prepare = render_area_prepare;
    r->render_area_finish = render_area_finish;

    r->capture_screen = capture_screen;
    r->signal_scene_change = signal_scene_change;
    r->signal_draw_atlas = signal_draw_atlas;
    r->clear_sprite_cache = clear_sprite_cache;
    r->draw_background = draw_background;
    r->set_anchor = set_anchor;
    r->last_present = last_present;
    r->move_target_smooth = move_target_smooth;
    r->draw_particles = draw_particles;
    r->set_lighting = set_lighting;
    r->draw_soft_shadow = draw_soft_shadow;
    r->draw_hud = draw_hud;
    r->hd_presentation = true;
}
