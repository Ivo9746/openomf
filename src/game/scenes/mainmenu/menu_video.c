#include <stdio.h>

#include "game/scenes/mainmenu/menu_video.h"
#include "game/scenes/mainmenu/menu_video_confirm.h"

#include "game/gui/gui.h"
#include "game/utils/settings.h"
#include "game/utils/version.h"
#include "utils/allocator.h"
#include "utils/c_array_util.h"
#include "utils/c_string_util.h"
#include "video/hd_pack.h"
#include "video/video.h"

struct resolution_t {
    int w;
    int h;
    const char *name;
} _resolutions[] = {
    {320,  200,  "320x200"  },
    {320,  240,  "320x240"  },
    {640,  400,  "640x400"  },
    {640,  480,  "640x480"  },
    {800,  480,  "800x480"  },
    {800,  600,  "800x600"  },
    {960,  600,  "960x600"  },
    {1024, 768,  "1024x768" },
    {1280, 720,  "1280x720" },
    {1280, 800,  "1280x800" },
    {1280, 960,  "1280x960" },
    {1280, 1024, "1280x1024"},
    {1366, 768,  "1366x768" },
    {1440, 900,  "1440x900" },
    {1600, 900,  "1600x900" },
    {1600, 1000, "1600x1000"},
    {1600, 1200, "1600x1200"},
    {1680, 1050, "1680x1050"},
    {1920, 1080, "1920x1080"},
    {1920, 1200, "1920x1200"},
    {1920, 1440, "1920x1440"},
    {2560, 1440, "2560x1440"},
    {2560, 1600, "2560x1600"},
    {3840, 2160, "3840x2160"},
    {4096, 2160, "4096x2160"},
    {4096, 3072, "4096x3072"},
    {7680, 4320, "7680x4320"},
    {8192, 4320, "8192x4320"},
};

struct framerate_t {
    int rate;
    const char *name;
    // TODO: Add 160, 240, 360 when we have a more precise delay method.
} _framerates[] = {
    {0,   "None"   },
    {30,  "30 fps" },
    {60,  "60 fps" },
    {75,  "75 fps" },
    {90,  "90 fps" },
    {120, "120 fps"},
    {144, "144 fps"},
};

struct framebuffer_scale_t {
    int factor;
    const char *name;
} _framebuffer_scaling_factors[] = {
    {1, "1x"},
    {2, "2x"},
    {4, "4x"},
    {8, "8x"},
};

typedef struct resolution_t resolution;
typedef struct framerate_t framerate;
typedef struct framebuffer_scale_t framebuffer_scale;

typedef struct {
    vec2i custom_resolution;
    bool is_custom_resolution;
    int custom_framerate_limit;
    bool is_custom_framerate_limit;
    settings_video old_video_settings;
} video_menu_data;

resolution *find_resolution_by_settings(settings *s) {
    int w = s->video.screen_w;
    int h = s->video.screen_h;

    for(unsigned i = 0; i < N_ELEMENTS(_resolutions); i++) {
        if(w == _resolutions[i].w && h == _resolutions[i].h) {
            return &_resolutions[i];
        }
    }
    return NULL;
}

framerate *find_framerate_by_settings(settings *s) {
    int rate = s->video.framerate_limit;
    for(unsigned i = 0; i < N_ELEMENTS(_framerates); i++) {
        if(rate == _framerates[i].rate) {
            return &_framerates[i];
        }
    }
    return NULL;
}

framebuffer_scale *find_framebuffer_scale_by_settings(settings *s) {
    int fb_scale = s->video.fb_scale;
    for(unsigned i = 0; i < N_ELEMENTS(_framebuffer_scaling_factors); i++) {
        if(fb_scale == _framebuffer_scaling_factors[i].factor) {
            return &_framebuffer_scaling_factors[i];
        }
    }
    return NULL;
}

void resolution_toggled(component *c, void *userdata, int pos) {
    video_menu_data *local = userdata;
    settings_video *v = &settings_get()->video;
    if(local->is_custom_resolution) {
        // The first index is always the custom resolution
        if(pos == 0) {
            v->screen_w = local->custom_resolution.x;
            v->screen_h = local->custom_resolution.y;
        } else {
            v->screen_w = _resolutions[pos - 1].w;
            v->screen_h = _resolutions[pos - 1].h;
        }
    } else {
        v->screen_w = _resolutions[pos].w;
        v->screen_h = _resolutions[pos].h;
    }
}

void framerate_toggled(component *c, void *userdata, int pos) {
    video_menu_data *local = userdata;
    settings_video *v = &settings_get()->video;
    if(local->is_custom_framerate_limit) {
        if(pos == 0) {
            v->framerate_limit = local->custom_framerate_limit;
        } else {
            v->framerate_limit = _framerates[pos - 1].rate;
        }
    } else {
        v->framerate_limit = _framerates[pos].rate;
    }
}

void fb_scaling_toggled(component *c, void *userdata, int pos) {
    settings_video *v = &settings_get()->video;
    v->fb_scale = _framebuffer_scaling_factors[pos].factor;
}

void renderer_toggled(component *c, void *userdata, int pos) {
    settings_video *v = &settings_get()->video;
    const char *renderer;
    video_get_renderer_info(pos, &renderer, NULL);
    strncpy_or_abort(v->renderer, renderer, sizeof(v->renderer));
}

// OpenGL3-HD: HD art on (HD) or off (Original+), applied at once.
static void hd_art_toggled(component *c, void *userdata, int pos) {
    char dir[256];
    snprintf(dir, sizeof(dir), "%s", hd_pack_configured_dir());
    hd_pack_configure(dir, pos != 0, hd_pack_configured_render_height());
    video_reinit_renderer();
}

// OpenGL3-HD: snapshot interpolation on or off, applied from the next frame.
static void interpolation_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_interpolation(pos != 0);
}

// OpenGL3-HD: particles, applied from the next frame.
static void particles_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_particles((hd_particles)pos);
}

// OpenGL3-HD: screen shake v2, applied from the next frame.
static void screen_shake_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_screen_shake(pos);
}

// OpenGL3-HD lighting, soft shadows and bloom (docs/hd-remaster/19-phase8-results.md), applied from the next frame.
static void lighting_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_lighting(pos != 0);
}

static void shadows_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_shadows((hd_shadows)pos);
}

static void bloom_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_bloom((hd_bloom)pos);
}

// OpenGL3-HD parallax and arena ambience (docs/hd-remaster/20-phase9-results.md), applied from the next frame.
static void parallax_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_parallax(pos != 0);
}

static void ambient_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_ambient((hd_ambient)pos);
}

// OpenGL3-HD fight HUD (docs/hd-remaster/21-phase10-results.md), applied from the next frame.
static void hud_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_hud(pos != 0);
}

// OpenGL3-HD: widescreen arenas on or off, applied from the next frame.
static void widescreen_toggled(component *c, void *userdata, int pos) {
    hd_pack_configure_widescreen(pos != 0);
}

void menu_video_done(component *c, void *u) {
    scene *s = u;
    video_menu_data *local = menu_get_userdata(component_get_parent(c));
    settings_video *v = &settings_get()->video;

    bool render_plugin_changed = strcmp(v->renderer, local->old_video_settings.renderer) != 0;
    if(render_plugin_changed) {
        video_close();
        video_init(v->renderer, v->screen_w, v->screen_h, v->fullscreen, v->vsync, v->aspect, v->framerate_limit,
                   v->fb_scale, v->scaling_mode);
        menu_set_submenu(component_get_parent(c), menu_video_confirm_create(s, &local->old_video_settings));
    } else if(local->old_video_settings.screen_w != v->screen_w || local->old_video_settings.screen_h != v->screen_h ||
              local->old_video_settings.fullscreen != v->fullscreen || local->old_video_settings.vsync != v->vsync ||
              local->old_video_settings.aspect != v->aspect ||
              local->old_video_settings.framerate_limit != v->framerate_limit ||
              local->old_video_settings.fb_scale != v->fb_scale ||
              local->old_video_settings.scaling_mode != v->scaling_mode) {
        video_reinit(v->screen_w, v->screen_h, v->fullscreen, v->vsync, v->aspect, v->framerate_limit, v->fb_scale,
                     v->scaling_mode);

        menu_set_submenu(component_get_parent(c), menu_video_confirm_create(s, &local->old_video_settings));
    } else {
        menu_finish(component_get_parent(c));
    }
}

void menu_video_free(component *c) {
    video_menu_data *local = menu_get_userdata(c);
    omf_free(local);
    menu_set_userdata(c, local);
}

void menu_video_submenu_done(component *c, component *submenu) {
    menu_finish(c);
}

component *menu_video_create(scene *s) {
    // Menu userdata
    video_menu_data *local = omf_calloc(1, sizeof(video_menu_data));
    local->old_video_settings = settings_get()->video;

    // Load settings etc.
    const char *offon_opts[] = {"OFF", "ON"};
    const char *aspect_opts[] = {"4:3", "NATIVE"};
    const char *scaling_opts[] = {"NEAREST", "BILINEAR", "CRT"};
    settings *setting = settings_get();

    // Create menu and its header
    component *menu = menu_create();
    menu_attach(menu, label_create_title("VIDEO"));
    menu_attach(menu, filler_create());

    // Renderer selector
    component *renderer_selector =
        textselector_create("API:", "Choose the video renderer API to use", renderer_toggled, local);
    menu_attach(menu, renderer_selector);

    // Add available renderers and make sure correct one is selected by default.
    const char *r_name;
    for(int r = 0; r < video_get_renderer_count(); r++) {
        video_get_renderer_info(r, &r_name, NULL);
        if(strcmp(r_name, "NULL") == 0) {
            continue;
        }
        textselector_add_option(renderer_selector, r_name);
        if(strcmp(r_name, setting->video.renderer) == 0) {
            textselector_set_pos(renderer_selector, r);
        }
    }

    // Resolution selector
    component *res_selector =
        textselector_create("RES:", "Choose the game resolution to use.", resolution_toggled, local);
    menu_attach(menu, res_selector);

    // If custom resolution is set, add it as first selection
    resolution *res = find_resolution_by_settings(setting);
    if(!res) {
        char tmp_label[32];
        snprintf(tmp_label, 32, "%dx%d", setting->video.screen_w, setting->video.screen_h);
        textselector_add_option(res_selector, tmp_label);
        local->custom_resolution.x = setting->video.screen_w;
        local->custom_resolution.y = setting->video.screen_h;
        local->is_custom_resolution = true;
    }

    // Add standard resolutions
    for(unsigned i = 0; i < N_ELEMENTS(_resolutions); i++) {
        textselector_add_option(res_selector, _resolutions[i].name);
        if(!local->is_custom_resolution && _resolutions[i].w == res->w && _resolutions[i].h == res->h) {
            textselector_set_pos(res_selector, i);
        }
    }

    // Framerate limiter selector
    component *framerate_limit_selector = textselector_create(
        "FPS:", "Limit framerate to a given value. This is useful for e.g. power saving.", framerate_toggled, local);
    menu_attach(menu, framerate_limit_selector);

    // If custom framerate is set, add it as first selection
    framerate *limit = find_framerate_by_settings(setting);
    if(!limit) {
        char tmp_label[32];
        snprintf(tmp_label, 32, "%d Hz", setting->video.framerate_limit);
        textselector_add_option(framerate_limit_selector, tmp_label);
        local->custom_framerate_limit = setting->video.framerate_limit;
        local->is_custom_framerate_limit = true;
    }

    // Add standard framerates
    for(unsigned i = 0; i < N_ELEMENTS(_framerates); i++) {
        textselector_add_option(framerate_limit_selector, _framerates[i].name);
        if(!local->is_custom_framerate_limit && limit != NULL && _framerates[i].rate == limit->rate) {
            textselector_set_pos(framerate_limit_selector, i);
        }
    }

    // Framerate limiter selector
    component *fb_scaling = textselector_create("FB SCALE:",
                                                "Set internal framebuffer scaling factor. You need to bump this if you "
                                                "are using higher resolution sprites from mods.",
                                                fb_scaling_toggled, local);
    menu_attach(menu, fb_scaling);

    // Add standard framebuffer scaling factors
    framebuffer_scale *scale = find_framebuffer_scale_by_settings(setting);
    for(unsigned i = 0; i < N_ELEMENTS(_framebuffer_scaling_factors); i++) {
        textselector_add_option(fb_scaling, _framebuffer_scaling_factors[i].name);
        if(scale != NULL && _framebuffer_scaling_factors[i].factor == scale->factor) {
            textselector_set_pos(fb_scaling, i);
        }
    }

    // scaling mode selector
    menu_attach(menu, textselector_create_bind_opts(
                          "SCALING:",
                          "Sets output scaling mode. Nearest=crisp, Bilinear=smooth, CRT=CRT emulation with scanlines.",
                          NULL, NULL, &setting->video.scaling_mode, scaling_opts, 3));

    // vsync and fullscreen
    menu_attach(menu, textselector_create_bind_opts("VSYNC", "Toggle vertical sync on or off.", NULL, NULL,
                                                    &setting->video.vsync, offon_opts, 2));
    menu_attach(menu, textselector_create_bind_opts("ASPECT", "Video aspect ratio. Original game is 4:3.", NULL, NULL,
                                                    &setting->video.aspect, aspect_opts, 2));
    menu_attach(menu, textselector_create_bind_opts("FULLSCREEN", "Run the game in a fullscreen window.", NULL, NULL,
                                                    &setting->video.fullscreen, offon_opts, 2));

    // Done button
    menu_attach(menu, button_create("DONE", "Return to the main menu.", false, false, menu_video_done, s));

    // Userdata & free function for it
    menu_set_userdata(menu, local);
    menu_set_free_cb(menu, menu_video_free);
    menu_set_submenu_done_cb(menu, menu_video_submenu_done);
    return menu;
}

static void menu_hd_done(component *c, void *userdata) {
    menu_finish(component_get_parent(c));
}

// OpenGL3-HD effects: particles, shake, light and the arenas (docs/hd-remaster/20-phase9-results.md). A page of
// their own: with parallax and ambience, HD OPTIONS has no room for all of them.
static component *menu_hd_effects_create(scene *s) {
    const char *offon_opts[] = {"OFF", "ON"};
    settings *setting = settings_get();
    component *menu = menu_create();
    menu_attach(menu, label_create_title("HD EFFECTS"));
    menu_attach(menu, filler_create());
    const char *particle_opts[] = {"OFF", "ON", "REPLACE"};
    menu_attach(menu,
                textselector_create_bind_opts("PARTICLES",
                                              "With the OpenGL3-HD renderer: sparks, dust and explosions. "
                                              "Replace hides the original sparks and scrap.",
                                              particles_toggled, NULL, &setting->video.particles, particle_opts, 3));
    const char *shake_opts[] = {"CLASSIC", "SMOOTH", "REDUCED", "OFF"};
    menu_attach(menu,
                textselector_create_bind_opts("SHAKE",
                                              "With the OpenGL3-HD renderer: smooth moves the screen between "
                                              "ticks too. Classic is the original.",
                                              screen_shake_toggled, NULL, &setting->video.screen_shake, shake_opts, 4));
    menu_attach(menu, textselector_create_bind_opts("LIGHTING",
                                                    "With the OpenGL3-HD renderer: arena light, and light from hits "
                                                    "and explosions.",
                                                    lighting_toggled, NULL, &setting->video.lighting, offon_opts, 2));
    const char *shadow_opts[] = {"CLASSIC", "SOFT"};
    menu_attach(menu, textselector_create_bind_opts("SHADOWS",
                                                    "With the OpenGL3-HD renderer: soft shadows under the robots. "
                                                    "Classic is the original.",
                                                    shadows_toggled, NULL, &setting->video.shadows, shadow_opts, 2));
    const char *bloom_opts[] = {"OFF", "LOW", "HIGH"};
    menu_attach(menu, textselector_create_bind_opts("BLOOM",
                                                    "With the OpenGL3-HD renderer: a glow around light brighter "
                                                    "than white.",
                                                    bloom_toggled, NULL, &setting->video.bloom, bloom_opts, 3));
    menu_attach(menu, textselector_create_bind_opts("PARALLAX",
                                                    "With the OpenGL3-HD renderer and an HD pack with background "
                                                    "layers: far layers shake less.",
                                                    parallax_toggled, NULL, &setting->video.parallax, offon_opts, 2));
    const char *ambient_opts[] = {"OFF", "LOW", "HIGH"};
    menu_attach(menu, textselector_create_bind_opts("AMBIENT",
                                                    "With the OpenGL3-HD renderer: embers, sparks and dust in the "
                                                    "arenas, and glowing hazards.",
                                                    ambient_toggled, NULL, &setting->video.ambient, ambient_opts, 3));
    menu_attach(menu, button_create("DONE", "Back to the HD options.", false, false, menu_hd_done, s));
    return menu;
}

static void menu_enter_hd_effects(component *c, void *userdata) {
    menu_set_submenu(component_get_parent(c), menu_hd_effects_create(userdata));
}

// OpenGL3-HD options. A menu of their own: the video menu has no room for more rows.
component *menu_hd_create(scene *s) {
    const char *offon_opts[] = {"OFF", "ON"};
    settings *setting = settings_get();
    component *menu = menu_create();
    menu_attach(menu, label_create_title("HD OPTIONS"));
    menu_attach(menu, filler_create());
    menu_attach(menu, textselector_create_bind_opts("HD ART",
                                                    "With the OpenGL3-HD renderer: draw HD art from the HD pack. Off "
                                                    "shows the original sprites.",
                                                    hd_art_toggled, NULL, &setting->video.hd_art, offon_opts, 2));
    component *wide =
        textselector_create_bind_opts("WIDESCREEN",
                                      "With the OpenGL3-HD renderer and 4:3 aspect: the arenas fill a "
                                      "wider window, up to 21:9. Menus stay 4:3.",
                                      widescreen_toggled, NULL, &setting->video.widescreen, offon_opts, 2);
    menu_attach(menu, wide);
    component *interpolation =
        textselector_create_bind_opts("SMOOTH MOTION",
                                      "With the OpenGL3-HD renderer: draw moving objects between two game ticks. "
                                      "Off shows each tick as it is.",
                                      interpolation_toggled, NULL, &setting->video.interpolation, offon_opts, 2);
    menu_attach(menu, interpolation);
    const char *hud_opts[] = {"CLASSIC", "HD"};
    menu_attach(menu, textselector_create_bind_opts("HUD",
                                                    "With the OpenGL3-HD renderer: sharp health bars, names and "
                                                    "scores at any resolution. Classic is the original.",
                                                    hud_toggled, NULL, &setting->video.hud, hud_opts, 2));
    menu_attach(menu,
                button_create("EFFECTS", "Particles, screen shake, light, shadows, glow, parallax and arena ambience.",
                              false, false, menu_enter_hd_effects, s));
    menu_attach(menu, filler_create());
    static char done_help[96];
    snprintf(done_help, sizeof(done_help), "Back to configuration. OpenOMF HD build %s, unofficial.",
             get_hd_edition_string());
    menu_attach(menu, button_create("DONE", done_help, false, false, menu_hd_done, s));
    return menu;
}
