#include "engine.h"
#include "audio/audio.h"
#include "console/console.h"
#include "controller/controller.h"
#include "controller/rec_controller.h"
#include "formats/altpal.h"
#include "formats/rec.h"
#include "game/art_viewer.h"
#include "game/common_defines.h"
#include "game/game_player.h"
#include "game/game_state.h"
#include "game/gui/osd/osd.h"
#include "game/presentation/arena_fx.h"
#include "game/presentation/effects.h"
#include "game/presentation/hud_fx.h"
#include "game/presentation/interpolation.h"
#include "game/presentation/lighting.h"
#include "game/presentation/presentation_events.h"
#include "game/presentation/presentation_trace.h"
#include "game/presentation/render_snapshot.h"
#include "game/presentation/screen_shake.h"
#include "game/protos/object.h"
#include "game/protos/scene.h"
#include "game/scenes/arena.h"
#include "game/utils/first_run.h"
#include "game/utils/settings.h"
#include "game/utils/state_trace.h"
#include "platform/time.h"
#include "resources/ids.h"
#include "resources/languages.h"
#include "resources/modmanager.h"
#include "resources/resource_files.h"
#include "resources/resource_paths.h"
#include "resources/sounds_loader.h"
#include "utils/allocator.h"
#include "utils/c_array_util.h"
#include "utils/c_string_util.h"
#include "utils/log.h"
#include "utils/miscmath.h"
#include "utils/png_writer.h"
#include "utils/random.h"
#include "utils/time_fmt.h"
#include "video/hd_pack.h"
#include "video/vga_state.h"
#include "video/video.h"
#include <SDL.h>
#include <inttypes.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TICKS_PER_FRAME 10
#define TICK_EXPIRY_MS 100

static int run = 0;
static int start_timeout = 30;
static int enable_screen_updates = 1;
static int debug_palette_number = 0;
static render_snapshot_buffer snapshots;
static render_snapshot interpolated_snapshot; // too large for the stack
static interp_stats interpolation_stats;
static fx_particle particles[EFFECTS_MAX_PARTICLES]; // too large for the stack
static video_lighting frame_lighting;

int engine_init(const engine_init_flags *init_flags) {
    const settings *setting = settings_get();

    const int w = init_flags->window_w > 0 ? init_flags->window_w : setting->video.screen_w;
    const int h = init_flags->window_h > 0 ? init_flags->window_h : setting->video.screen_h;
    const int fs = setting->video.fullscreen;
    const int vsync = setting->video.vsync;
    const int aspect = setting->video.aspect;
    const int fb_scale = setting->video.fb_scale;
    const int scaling_mode = setting->video.scaling_mode;
    const int framerate_limit = init_flags->fps_limit >= 0 ? init_flags->fps_limit : setting->video.framerate_limit;
    const int frequency = setting->sound.sample_rate;
    const int resampler = setting->sound.music_resampler;
    const bool mono = setting->sound.music_mono;
    const float music_volume = setting->sound.music_vol / 10.0;
    const float sound_volume = setting->sound.sound_vol / 10.0;
    const char *player = setting->sound.player;
    const char *renderer = setting->video.renderer;

    if(strlen(init_flags->force_audio_backend) > 0) {
        player = init_flags->force_audio_backend;
    }
    if(strlen(init_flags->force_renderer) > 0) {
        renderer = init_flags->force_renderer;
    }

    // Simulation state trace for regression tests (no-op unless --state-trace was given)
    if(!state_trace_open(&init_flags->state_trace)) {
        goto exit_0;
    }
    if(!presentation_trace_open(&init_flags->presentation_trace)) {
        goto exit_0;
    }
    if(!effects_trace_open(&init_flags->effects_trace)) {
        goto exit_0;
    }
    effects_reset();

    // HD renderer: the pack from --hd-pack, else from the settings, else the "hd" folder in the user data (where a
    // player can put one: an installed game folder is not writable), else the "hd" folder in the resource folder.
    path hd_dir;
    path user_hd_pack = get_state_dir();
    path_append(&user_hd_pack, "hd");
    path_append(&user_hd_pack, "atlas.tsv");
    if(path_is_set(&init_flags->hd_pack)) {
        hd_dir = init_flags->hd_pack;
    } else if(setting->video.hd_pack != NULL && strlen(setting->video.hd_pack) > 0) {
        path_from_c(&hd_dir, setting->video.hd_pack);
    } else if(path_is_file(&user_hd_pack)) {
        hd_dir = get_state_dir();
        path_append(&hd_dir, "hd");
    } else {
        hd_dir = get_resource_dir();
        path_append(&hd_dir, "hd");
    }
    hd_pack_configure(path_c(&hd_dir), setting->video.hd_art != 0, init_flags->hd_render_height);
    hd_pack_configure_widescreen(init_flags->widescreen || setting->video.widescreen != 0);
    hd_pack_configure_interpolation(!init_flags->no_interpolation && setting->video.interpolation != 0);
    hd_pack_configure_particles(
        (hd_particles)(init_flags->particles >= 0 ? init_flags->particles : setting->video.particles));
    hd_pack_configure_screen_shake(init_flags->screen_shake >= 0 ? init_flags->screen_shake
                                                                 : setting->video.screen_shake);
    hd_pack_configure_lighting((init_flags->lighting >= 0 ? init_flags->lighting : setting->video.lighting) != 0);
    hd_pack_configure_shadows((hd_shadows)(init_flags->shadows >= 0 ? init_flags->shadows : setting->video.shadows));
    hd_pack_configure_bloom((hd_bloom)(init_flags->bloom >= 0 ? init_flags->bloom : setting->video.bloom));
    hd_pack_configure_parallax((init_flags->parallax >= 0 ? init_flags->parallax : setting->video.parallax) != 0);
    hd_pack_configure_ambient((hd_ambient)(init_flags->ambient >= 0 ? init_flags->ambient : setting->video.ambient));
    hd_pack_configure_hud((init_flags->hud >= 0 ? init_flags->hud : setting->video.hud) != 0);

    // Initialize everything.
    video_scan_renderers();
    audio_scan_backends();
    if(!video_init(renderer, w, h, fs, vsync, aspect, framerate_limit, fb_scale, scaling_mode)) {
        // The HD renderer needs a little more of the GPU than the classic one (floating-point render targets). If
        // it was not forced, fall back to the classic renderer and keep that choice in the settings.
        if(strlen(init_flags->force_renderer) > 0 || strcmp(renderer, FIRST_RUN_RENDERER) != 0) {
            goto exit_0;
        }
        log_error("Renderer %s failed, falling back to %s", renderer, FIRST_RUN_FALLBACK_RENDERER);
        strncpy_or_truncate(settings_get()->video.renderer, FIRST_RUN_FALLBACK_RENDERER,
                            sizeof(settings_get()->video.renderer));
        renderer = settings_get()->video.renderer;
        if(!video_init(renderer, w, h, fs, vsync, aspect, framerate_limit, fb_scale, scaling_mode)) {
            goto exit_0;
        }
    }
    if(!audio_init(player, frequency, mono, resampler, music_volume, sound_volume)) {
        goto exit_1;
    }
    if(!sounds_loader_init()) {
        goto exit_2;
    }
    if(!lang_init()) {
        goto exit_3;
    }
    if(!fonts_init()) {
        goto exit_4;
    }
    if(altpals_init()) {
        goto exit_5;
    }
    if(!console_init()) {
        goto exit_6;
    }
    if(!osd_init()) {
        goto exit_7;
    }
    if(!modmanager_init()) {
        goto exit_8;
    }
    vga_state_init();

    // Return successfully
    run = 1;
    log_info("Engine initialization successful.");
    return 0;

    // If something failed, close in correct order
exit_8:
    osd_close();
exit_7:
    console_close();
exit_6:
    altpals_close();
exit_5:
    fonts_close();
exit_4:
    lang_close();
exit_3:
    sounds_loader_close();
exit_2:
    audio_close();
exit_1:
    video_close();
exit_0:
    effects_trace_close();
    presentation_trace_close();
    state_trace_close();
    return 1;
}

static void engine_check_and_replace_game_state(game_state **_gs) {
    game_state *old_gs = *_gs;
    if(old_gs->new_state) {
        // somebody wants to replace the game state
        game_state *new_gs = old_gs->new_state;
        *_gs = new_gs;
        // The screen stays where it is until the next tick moves it
        new_gs->shake_offset_x = old_gs->shake_offset_x;
        new_gs->shake_offset_y = old_gs->shake_offset_y;
        game_state_free(old_gs);
        omf_free(old_gs);

        // apply palette transforms
        game_state_palette_transform(new_gs);
        vga_state_render();
    }
}

// Regression test (--hazard-check): every hazard hit must happen where a hazard is drawn, in the tick of the hit or
// the tick before it (a hazard can be gone after hitting). The glow, sparks and light of hazards are drawn from those
// same objects (arena_fx.h), so this checks that hazard visuals line up with the hits.
#define HAZARD_CHECK_MARGIN 16.0f // units around a hazard's sprite
static bool hazard_check_on = false;
static uint32_t hazard_check_cursor;
static arena_fx_rect hazard_check_rects[2][ARENA_FX_MAX_HAZARDS];
static int hazard_check_count[2];
static int hazard_check_current;
static uint64_t hazard_check_hits;
static uint64_t hazard_check_seen;
static uint64_t hazard_check_ticks; // ticks with a hazard drawn

static bool hazard_check_near(int which, vec2i pos) {
    for(int i = 0; i < hazard_check_count[which]; i++) {
        const arena_fx_rect *r = &hazard_check_rects[which][i];
        if((float)pos.x >= r->x - HAZARD_CHECK_MARGIN && (float)pos.x <= r->x + r->w + HAZARD_CHECK_MARGIN &&
           (float)pos.y >= r->y - HAZARD_CHECK_MARGIN && (float)pos.y <= r->y + r->h + HAZARD_CHECK_MARGIN) {
            return true;
        }
    }
    return false;
}

static void engine_hazard_check_tick(const render_snapshot *current) {
    hazard_check_current = !hazard_check_current;
    hazard_check_count[hazard_check_current] =
        arena_fx_hazards(current, hazard_check_rects[hazard_check_current], ARENA_FX_MAX_HAZARDS);
    if(hazard_check_count[hazard_check_current] > 0) {
        hazard_check_ticks++;
    }
    presentation_event ev;
    while(presentation_events_read(&hazard_check_cursor, &ev)) {
        if(ev.type != PRESENTATION_EVENT_HIT_HAZARD || ev.replayed) {
            continue;
        }
        hazard_check_hits++;
        if(hazard_check_near(hazard_check_current, ev.pos) || hazard_check_near(!hazard_check_current, ev.pos)) {
            hazard_check_seen++;
        } else {
            log_info("Hazard check: hazard hit in tick %u at (%d, %d), where no hazard is drawn", ev.tick, ev.pos.x,
                     ev.pos.y);
        }
    }
}

// HD HUD: health of past ticks for its damage trail, and the HUD of the frame
static hud_trail hud_trail_state;
static video_hud frame_hud; // too large for the stack

// Regression tests (--hud-check): every tick, what the HD HUD shows (from the snapshot, at the tick and between it
// and the tick before) must be what the game state says: bar fills, flashing and texts.
static bool hud_check_on = false;
static uint64_t hud_check_ticks;
static uint64_t hud_check_frames;
static uint64_t hud_check_mismatches;
static render_snapshot hud_check_between; // too large for the stack

static bool hud_text_equal(const char *shown, const char *truth) {
    return strcmp(shown, truth != NULL ? truth : "") == 0;
}

static void hud_check_mismatch(uint32_t tick, int player, const char *what) {
    if(hud_check_mismatches < 10) {
        log_error("HUD check: tick %" PRIu32 ", player %d: %s differs from the game state", tick, player + 1, what);
    }
    hud_check_mismatches++;
}

static void hud_check_model(const hud_model *m, const game_state_hud_truth *truth, uint32_t tick) {
    hud_check_frames++;
    if(m->visible != (truth->valid && !truth->hidden)) {
        hud_check_mismatch(tick, 0, "visibility");
        return;
    }
    if(!m->visible) {
        return;
    }
    for(int i = 0; i < 2; i++) {
        const snap_hud_player *p = &m->hud->players[i];
        if(m->health[i].fill != truth->players[i].health || m->health[i].trail < m->health[i].fill) {
            hud_check_mismatch(tick, i, "health bar");
        }
        if(m->endurance[i].fill != truth->players[i].endurance) {
            hud_check_mismatch(tick, i, "endurance bar");
        }
        if(m->endurance[i].flash != truth->players[i].flash) {
            hud_check_mismatch(tick, i, "endurance flashing");
        }
        if(p->show_name != truth->players[i].show_name ||
           (p->show_name &&
            (!hud_text_equal(p->name, truth->players[i].name) || !hud_text_equal(p->har, truth->players[i].har)))) {
            hud_check_mismatch(tick, i, "name");
        }
        if(p->show_total != truth->players[i].show_total || !hud_text_equal(p->total, truth->players[i].total)) {
            hud_check_mismatch(tick, i, "score");
        }
        bool texts_ok = p->text_count == truth->players[i].text_count;
        for(int t = 0; texts_ok && t < p->text_count; t++) {
            texts_ok = hud_text_equal(p->texts[t].text, truth->players[i].texts[t]) &&
                       p->texts[t].x == truth->players[i].text_x[t] && p->texts[t].y == truth->players[i].text_y[t];
        }
        if(!texts_ok) {
            hud_check_mismatch(tick, i, "score texts");
        }
    }
}

static void engine_hud_check_tick(game_state *gs) {
    game_state_hud_truth truth;
    game_state_hud_truth_of(gs, &truth);
    const render_snapshot *current = render_snapshot_buffer_current(&snapshots);
    const render_snapshot *previous = render_snapshot_buffer_previous(&snapshots);
    if(!truth.valid && !current->hud.valid) {
        return;
    }
    hud_check_ticks++;
    hud_model model;
    hud_model_build(current, &hud_trail_state, (float)current->tick, &model);
    hud_check_model(&model, &truth, current->tick);
    // Between the tick before and this one, as a frame drawn with smooth motion
    if(render_snapshot_can_interpolate(previous, current)) {
        render_snapshot_interpolate(previous, current, 0.5f, &hud_check_between, NULL);
        hud_model_build(&hud_check_between, &hud_trail_state, (float)previous->tick + 0.5f, &model);
        hud_check_model(&model, &truth, current->tick);
    }
}

// Copy what the finished dynamic tick left to draw
static void engine_snapshot_tick(game_state *gs) {
    const size_t allocations = omf_allocation_count();
    render_snapshot_buffer_advance(&snapshots, gs);
    presentation_trace_add_allocations(omf_allocation_count() - allocations);
    presentation_trace_tick(gs, render_snapshot_buffer_current(&snapshots));
    const render_snapshot *current = render_snapshot_buffer_current(&snapshots);
    effects_update(current->tick, current->scene_id, state_trace_covers_tick(gs));
    if(hazard_check_on) {
        engine_hazard_check_tick(current);
    }
    hud_trail_observe(&hud_trail_state, current);
    if(hud_check_on) {
        engine_hud_check_tick(gs);
    }
}

// Copy of the snapshot without the classic sparks, oil and scrap, when particles replace them.
static const render_snapshot *without_debris(const render_snapshot *src) {
    render_snapshot *dst = &interpolated_snapshot;
    if(src != dst) {
        memcpy(dst, src, offsetof(render_snapshot, objects));
    }
    int n = 0;
    for(int i = 0; i < src->count; i++) {
        if(!src->objects[i].debris) {
            dst->objects[n++] = src->objects[i];
        }
    }
    dst->count = n;
    return dst;
}

// OpenGL3-HD effects: screen shake v2 and particles, at the same time as the objects (alpha).
static void engine_render_effects_prepare(const render_snapshot *drawn, float alpha) {
    const render_snapshot *current = render_snapshot_buffer_current(&snapshots);
    const render_snapshot *previous = render_snapshot_buffer_previous(&snapshots);
    const screen_shake_mode shake = (screen_shake_mode)hd_pack_configured_screen_shake();
    if(video_hd_presentation() && shake != SCREEN_SHAKE_CLASSIC) {
        float x, y;
        screen_shake_offset(previous, current, alpha, shake, &x, &y);
        video_move_target_smooth(x, y);
    } else {
        video_move_target(drawn->shake_x, drawn->shake_y);
    }
}

// The display time in ticks of effects and light. In a hit pause the tick stands still, and so do they.
static float engine_display_time(float alpha) {
    const render_snapshot *current = render_snapshot_buffer_current(&snapshots);
    const render_snapshot *previous = render_snapshot_buffer_previous(&snapshots);
    float time = (float)current->tick;
    if(render_snapshot_can_interpolate(previous, current) && previous->tick != current->tick) {
        time = (float)previous->tick + clampf(alpha, 0.0f, 1.0f);
    }
    return time;
}

// Particles of effects (PARTICLES) and of the arena's ambience and hazards (AMBIENT), from the snapshot drawn.
static void engine_render_particles(const render_snapshot *snapshot, float alpha) {
    const bool effects = hd_pack_configured_particles() != HD_PARTICLES_OFF;
    const hd_ambient ambient = hd_pack_configured_ambient();
    if(!video_hd_presentation() || !video_has_particles() || (!effects && ambient == HD_AMBIENT_OFF)) {
        return;
    }
    const float time = engine_display_time(alpha);
    int count = effects ? effects_build(time, particles, EFFECTS_MAX_PARTICLES) : 0;
    count += arena_fx_build(snapshot, time, (int)ambient, particles + count, EFFECTS_MAX_PARTICLES - count);
    video_draw_particles(particles, count);
}

// OpenGL3-HD lighting and bloom. Not set when both are off: the renderer then draws as before Phase 8.
static void engine_render_lighting(const render_snapshot *snapshot, float alpha) {
    const bool lit = hd_pack_configured_lighting();
    const hd_bloom bloom = hd_pack_configured_bloom();
    if(!video_hd_presentation() || !video_has_lighting() || (!lit && bloom == HD_BLOOM_OFF)) {
        return;
    }
    const float time = engine_display_time(alpha);
    if(lighting_build(snapshot->scene_id, time, lit, lighting_bloom_strength((int)bloom), &frame_lighting)) {
        if(lit) {
            // Glowing hazards light up their surroundings too, after the lights of effects
            frame_lighting.light_count += arena_fx_lights(snapshot, time, (int)hd_pack_configured_ambient(),
                                                          frame_lighting.lights + frame_lighting.light_count,
                                                          VIDEO_MAX_LIGHTS - frame_lighting.light_count);
        }
        video_set_lighting(&frame_lighting);
    }
}

// OpenGL3-HD HUD, in place of the arena's classic HUD (arena_render_overlay draws none then).
// The HD HUD, drawn over the finished picture. Not while the pause menu is open: the menu is part of the classic
// picture, and the HUD would cover it.
static void engine_render_hud(game_state *gs, const render_snapshot *snapshot, float alpha) {
    if(!snapshot->hud.valid || !hud_fx_replaces_classic() || arena_menu_visible(game_state_get_scene(gs))) {
        return;
    }
    hud_model model;
    hud_model_build(snapshot, &hud_trail_state, engine_display_time(alpha), &model);
    if(hud_fx_build(&model, hud_fx_font(), &frame_hud) > 0) {
        video_draw_hud(&frame_hud);
    }
}

// Draws the game from the current snapshot. The caller may draw more on top, and must call video_render_finish().
// alpha is how far the time is between the last dynamic tick and the next one: with snapshot interpolation
// (OpenGL3-HD) objects are drawn that far between the tick before and the last tick, 1 draws the last tick.
// Returns whether the frame was interpolated.
static bool engine_render_game(game_state *gs, float alpha) {
    const size_t allocations = omf_allocation_count();
    render_snapshot_buffer_refresh(&snapshots, gs);
    presentation_trace_add_allocations(omf_allocation_count() - allocations);

    const render_snapshot *snapshot = render_snapshot_buffer_current(&snapshots);
    bool interpolated = false;
    if(alpha < 1.0f && video_hd_presentation() && hd_pack_configured_interpolation()) {
        const render_snapshot *previous = render_snapshot_buffer_previous(&snapshots);
        interpolated = render_snapshot_can_interpolate(previous, snapshot);
        render_snapshot_interpolate(previous, snapshot, alpha, &interpolated_snapshot, &interpolation_stats);
        snapshot = &interpolated_snapshot;
    }
    if(video_hd_presentation() && hd_pack_configured_particles() == HD_PARTICLES_REPLACE) {
        snapshot = without_debris(snapshot);
    }
    engine_render_effects_prepare(snapshot, alpha);
    video_render_prepare(game_state_get_framebuffer_options(gs));
    game_state_render_snapshot(gs, snapshot);
    engine_render_particles(snapshot, alpha);
    engine_render_lighting(snapshot, alpha);
    engine_render_hud(gs, snapshot, alpha);
    return interpolated;
}

void save_screenshot(const irect *r, unsigned char *data, bool flip) {
    char *time = format_time();
    path filename = get_screenshot_filename(time);
    if(write_rgb_png(&filename, r->w, r->h, data, false, flip)) {
        log_info("Got a screenshot: %s", path_c(&filename));
    } else {
        log_error("Screenshot write operation failed (%s)", path_c(&filename));
    }
    omf_free(time);
}

// Regression tests (--rollback-test): every N ticks of a REC fight, go back N ticks and run them again out of sight,
// the way netplay does after a late input. The state run again must equal the one it replaces, and the game goes on
// with it, so the REC's golden traces check every tick after it as well. The global random generator and the object
// id counter are not part of the game state, so the test saves and restores them (netplay does not; see doc 17).
static game_state *rollback_base = NULL;
static uint32_t rollback_base_seed = 0;
static uint32_t rollback_base_object_id = 0;
// The controllers are not part of the game state, and the REC controller's direction repeat delay counts down in the
// static ticks, which are not run again. Their state before each dynamic tick is recorded, and set again before the
// same tick runs again: the same inputs, as netplay replays its input transcript.
#define ROLLBACK_MAX_TICKS 1024 // dynamic ticks (hit pauses included) between two rollbacks
typedef struct rollback_controller {
    int current, last, repeat, repeat_tick, queued;
    uint32_t rec_last_tick; // REC controllers read each tick once
} rollback_controller;
static rollback_controller rollback_inputs[ROLLBACK_MAX_TICKS][2];
static uint32_t rollback_input_count = 0;
static uint32_t rollback_last_tick = UINT32_MAX;
static uint64_t rollback_count = 0;
static uint64_t rollback_ticks = 0;
static uint64_t rollback_mismatches = 0;

static void rollback_drop_base(void) {
    if(rollback_base != NULL) {
        game_state_free(rollback_base);
        omf_free(rollback_base);
        rollback_base = NULL;
    }
}

static void rollback_save_controllers(game_state *gs, rollback_controller saved[2]) {
    for(int i = 0; i < 2; i++) {
        const controller *c = game_player_get_ctrl(game_state_get_player(gs, i));
        if(c != NULL) {
            rollback_controller *s = &saved[i];
            s->current = c->current;
            s->last = c->last;
            s->repeat = c->repeat;
            s->repeat_tick = c->repeat_tick;
            s->queued = c->queued;
            s->rec_last_tick = c->type == CTRL_TYPE_REC ? rec_controller_get_last_tick(c) : 0;
        }
    }
}

static void rollback_restore_controllers(game_state *gs, const rollback_controller saved[2]) {
    for(int i = 0; i < 2; i++) {
        controller *c = game_player_get_ctrl(game_state_get_player(gs, i));
        if(c != NULL) {
            c->gs = gs;
            c->current = saved[i].current;
            c->last = saved[i].last;
            c->repeat = saved[i].repeat;
            c->repeat_tick = saved[i].repeat_tick;
            c->queued = saved[i].queued;
            if(c->type == CTRL_TYPE_REC) {
                rec_controller_set_last_tick(c, saved[i].rec_last_tick);
            }
        }
    }
}

// Before each dynamic tick: record the controllers for the rollback test.
static void engine_rollback_record(game_state *gs) {
    if(rollback_base == NULL) {
        return;
    }
    if(rollback_input_count >= ROLLBACK_MAX_TICKS || gs->int_tick - rollback_base->int_tick != rollback_input_count) {
        rollback_drop_base(); // too long, or not the ticks that follow the saved state
        return;
    }
    rollback_save_controllers(gs, rollback_inputs[rollback_input_count++]);
}

static bool rollback_can_test(game_state *gs) {
    if(!is_rec_playback(gs) || !scene_is_arena(gs->sc) || gs->next_id != gs->this_id || gs->new_state != NULL) {
        return false;
    }
    for(int i = 0; i < 2; i++) {
        if(game_state_find_object(gs, game_player_get_har_obj_id(game_state_get_player(gs, i))) == NULL) {
            return false;
        }
    }
    return true;
}

static void engine_rollback_test(game_state **gs_ptr, const engine_init_flags *init_flags) {
    game_state *gs = *gs_ptr;
    const int every = init_flags->rollback_test;
    if(every <= 0) {
        return;
    }
    if(!rollback_can_test(gs)) {
        rollback_drop_base();
        return;
    }
    if(gs->tick % (uint32_t)every != 0 || gs->tick == rollback_last_tick) {
        return; // also while a hit pause holds the tick
    }
    rollback_last_tick = gs->tick;

    if(rollback_base != NULL && rollback_base->rec_playback_id == gs->rec_playback_id &&
       rollback_base->tick < gs->tick) {
        game_state *replay = rollback_base;
        rollback_base = NULL;
        const uint32_t seed = rand_get_seed();
        const uint32_t object_id = object_get_next_id();
        rand_seed(rollback_base_seed);
        object_set_next_id(rollback_base_object_id);

        const uint32_t from = replay->tick;
        replay->offscreen = true;
        presentation_events_rewind(from);
        rollback_controller now[2];
        rollback_save_controllers(gs, now);
        for(uint32_t i = 0; replay->int_tick < gs->int_tick && i < rollback_input_count; i++) {
            rollback_restore_controllers(replay, rollback_inputs[i]);
            game_state_dynamic_tick(replay, false);
        }
        rollback_restore_controllers(replay, now);
        replay->offscreen = false;

        const uint32_t expected = state_trace_full_hash(gs);
        const uint32_t actual = state_trace_full_hash(replay);
        if(replay->tick != gs->tick || actual != expected || rand_get_seed() != seed ||
           object_get_next_id() != object_id) {
            rollback_mismatches++;
            log_error("Rollback test: ticks %" PRIu32 "..%" PRIu32 " ran differently the second time: tick %" PRIu32
                      " hash %08" PRIx32 " (expected tick %" PRIu32 " hash %08" PRIx32 ")",
                      from, gs->tick, replay->tick, actual, gs->tick, expected);
        }
        rollback_count++;
        rollback_ticks += gs->tick - from;

        // Go on with the state that was run again
        replay->shake_offset_x = gs->shake_offset_x;
        replay->shake_offset_y = gs->shake_offset_y;
        gs->new_state = replay;
        engine_check_and_replace_game_state(gs_ptr);
        gs = *gs_ptr;
    }

    rollback_base = omf_calloc(1, sizeof(game_state));
    game_state_clone(gs, rollback_base);
    rollback_base_seed = rand_get_seed();
    rollback_base_object_id = object_get_next_id();
    rollback_input_count = 0;
}

// Regression tests (--screenshot-at): the frame is drawn right after the requested arena tick, so its
// content depends only on the simulation, not on how ticks and frames interleave in wall-clock time.
static path test_screenshot_file;
static unsigned int test_screenshot_rec_id = UINT32_MAX;
static uint32_t test_screenshots_taken = 0; // bit per --screenshot-at entry, for the current recording/match

static void save_test_screenshot(const irect *r, unsigned char *data, bool flip) {
    if(write_rgb_png(&test_screenshot_file, r->w, r->h, data, false, flip)) {
        log_info("Test screenshot: %s", path_c(&test_screenshot_file));
    } else {
        log_error("Test screenshot write failed (%s)", path_c(&test_screenshot_file));
    }
}

static void engine_take_test_screenshots(game_state *gs, const engine_init_flags *init_flags) {
    if(init_flags->screenshot_count == 0 || !scene_is_arena(gs->sc) || gs->next_id != gs->this_id) {
        return;
    }
    if(gs->rec_playback_id != test_screenshot_rec_id || gs->tick <= 1) {
        test_screenshot_rec_id = gs->rec_playback_id;
        test_screenshots_taken = 0;
    }
    for(int i = 0; i < init_flags->screenshot_count; i++) {
        // Hit pause repeats a tick number; capture each requested tick once.
        if(init_flags->screenshot_ticks[i] != gs->tick || (test_screenshots_taken & (1u << i))) {
            continue;
        }
        test_screenshots_taken |= 1u << i;

        char name[64];
        snprintf(name, sizeof(name), "rec%u-tick%05u.png", gs->rec_playback_id, (unsigned)gs->tick);
        test_screenshot_file = init_flags->screenshot_dir;
        path_append(&test_screenshot_file, name);

        // The OpenGL3 shadow shader samples up to one row below the sprite, where the texture atlas may hold
        // a neighbour or leftovers of earlier frames. How many frames were drawn before this one depends on
        // the wall clock, so start the captured frame from an empty atlas.
        video_clear_sprite_cache();

        // Same sequence as a normal frame in engine_run()
        game_state_palette_transform(gs);
        vga_state_render();
        engine_render_game(gs, init_flags->screenshot_alpha);
        osd_render();
        console_render();
        video_schedule_screenshot(save_test_screenshot);
        video_render_finish();
    }
}

// --scene-tour: every scene in turn. Menus are captured after a number of static (menu) ticks, arenas after the same
// number of dynamic (simulation) ticks, so that the captured frame does not depend on the wall clock.
// Not SCENE_TRN_CUTSCENE (only valid during a tournament) or SCENE_LOBBY (network).
static const unsigned int tour_scenes[] = {SCENE_INTRO,  SCENE_MENU,   SCENE_CREDITS,    SCENE_MECHLAB, SCENE_VS,
                                           SCENE_MELEE,  SCENE_NEWSROOM, SCENE_ARENA0,   SCENE_ARENA1,  SCENE_ARENA2,
                                           SCENE_ARENA3, SCENE_ARENA4, SCENE_SCOREBOARD, SCENE_END,     SCENE_END1,
                                           SCENE_END2};
static unsigned int tour_step = 0;
static int tour_ticks = 0;
static unsigned int tour_scene_id = SCENE_NONE;

static void engine_scene_tour(game_state *gs, const engine_init_flags *init_flags, bool dynamic_tick) {
    if(init_flags->scene_tour_ticks == 0 || gs->next_id != gs->this_id || scene_is_arena(gs->sc) != dynamic_tick) {
        return;
    }
    if(gs->this_id != tour_scene_id) {
        tour_scene_id = gs->this_id;
        tour_ticks = 0;
    }
    if(++tour_ticks < init_flags->scene_tour_ticks) {
        return;
    }

    char name[64];
    snprintf(name, sizeof(name), "tour%02u-scene%02u.png", tour_step, gs->this_id);
    test_screenshot_file = init_flags->screenshot_dir;
    path_append(&test_screenshot_file, name);
    video_clear_sprite_cache();
    game_state_palette_transform(gs);
    vga_state_render();
    engine_render_game(gs, 1.0f);
    osd_render();
    console_render();
    video_schedule_screenshot(save_test_screenshot);
    video_render_finish();

    if(tour_step < N_ELEMENTS(tour_scenes)) {
        game_state_set_next(gs, tour_scenes[tour_step]);
    } else {
        game_state_set_next(gs, SCENE_NONE);
    }
    tour_step++;
}

// --benchmark: frame times, and the latency from keyboard input to the presented frame.
//
// Frame times are the times between presented frames (video_last_present()), or between finished frames when the
// renderer does not report its presents. For the latency, the loop records when it polled input (SDL updates the
// keyboard state there), when each dynamic tick ran (the tick reads the keyboard state), and when each frame was
// presented and which tick it shows. engine_benchmark_report() then follows a key press made at many evenly spread
// moments through that timeline. This is the latency inside the game: the time the OS takes to deliver the key and
// the time the display takes to show the frame are not in it.
#define BENCHMARK_MAX_FRAMES (1 << 18)
#define BENCHMARK_WARMUP_FRAMES 60
#define LATENCY_SAMPLES 100000

typedef struct benchmark_frame {
    uint64_t present;  // performance counter
    uint32_t tick;     // newest dynamic tick in the frame, counted from 1
    bool interpolated; // drawn between that tick and the one before
} benchmark_frame;

static benchmark_frame *bench_frames = NULL;
static int bench_frame_count = 0;
static uint64_t *bench_polls = NULL; // when input was polled
static int bench_poll_count = 0;
static uint64_t *bench_ticks = NULL; // bench_ticks[i]: when dynamic tick i + 1 started
static uint32_t bench_tick_count = 0;

static void engine_benchmark_poll(const engine_init_flags *init_flags) {
    if(!init_flags->benchmark) {
        return;
    }
    if(bench_polls == NULL) {
        bench_polls = omf_calloc(BENCHMARK_MAX_FRAMES, sizeof(uint64_t));
        bench_ticks = omf_calloc(BENCHMARK_MAX_FRAMES, sizeof(uint64_t));
        bench_frames = omf_calloc(BENCHMARK_MAX_FRAMES, sizeof(benchmark_frame));
    }
    if(bench_poll_count < BENCHMARK_MAX_FRAMES) {
        bench_polls[bench_poll_count++] = SDL_GetPerformanceCounter();
    }
}

static void engine_benchmark_tick(const engine_init_flags *init_flags) {
    if(init_flags->benchmark && bench_ticks != NULL && bench_tick_count < BENCHMARK_MAX_FRAMES) {
        bench_ticks[bench_tick_count++] = SDL_GetPerformanceCounter();
    }
}

static void engine_benchmark_frame(const engine_init_flags *init_flags, bool interpolated) {
    if(!init_flags->benchmark || bench_frames == NULL || bench_frame_count >= BENCHMARK_MAX_FRAMES) {
        return;
    }
    benchmark_frame *frame = &bench_frames[bench_frame_count++];
    frame->present = video_last_present();
    if(frame->present == 0) {
        frame->present = SDL_GetPerformanceCounter();
    }
    frame->tick = bench_tick_count;
    frame->interpolated = interpolated;
}

static int compare_floats(const void *a, const void *b) {
    const float fa = *(const float *)a;
    const float fb = *(const float *)b;
    return (fa > fb) - (fa < fb);
}

static double perf_to_ms(uint64_t perf) {
    return (double)perf * 1000.0 / (double)SDL_GetPerformanceFrequency();
}

typedef struct benchmark_stats {
    double avg;
    double median;
    double p95;
    double p99;
    double max;
    double stddev;
} benchmark_stats;

// Sorts values.
static benchmark_stats get_stats(float *values, int n) {
    benchmark_stats s;
    double total = 0;
    for(int i = 0; i < n; i++) {
        total += values[i];
    }
    s.avg = total / n;
    double square = 0;
    for(int i = 0; i < n; i++) {
        square += (values[i] - s.avg) * (values[i] - s.avg);
    }
    s.stddev = sqrt(square / n);
    qsort(values, (size_t)n, sizeof(float), compare_floats);
    s.median = values[n / 2];
    s.p95 = values[(int)(n * 0.95)];
    s.p99 = values[(int)(n * 0.99)];
    s.max = values[n - 1];
    return s;
}

static void benchmark_print(const char *line) {
    log_info("%s", line);
    printf("%s\n", line);
}

// Index of the first value at or after the given time, or n if there is none.
static int first_at_or_after(const uint64_t *values, int n, uint64_t time) {
    int lo = 0;
    int hi = n;
    while(lo < hi) {
        const int mid = lo + (hi - lo) / 2;
        if(values[mid] < time) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

// Index of the first frame that shows the given tick, or bench_frame_count if there is none.
static int first_frame_with_tick(uint32_t tick) {
    int lo = 0;
    int hi = bench_frame_count;
    while(lo < hi) {
        const int mid = lo + (hi - lo) / 2;
        if(bench_frames[mid].tick < tick) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

static void engine_benchmark_latency(void) {
    if(bench_frame_count <= BENCHMARK_WARMUP_FRAMES + 1 || bench_poll_count < 2 || bench_tick_count < 2) {
        return;
    }
    const uint64_t start = bench_frames[BENCHMARK_WARMUP_FRAMES].present;
    const uint64_t end = bench_frames[bench_frame_count - 1].present;
    float *to_tick = omf_calloc(LATENCY_SAMPLES, sizeof(float));
    float *to_first = omf_calloc(LATENCY_SAMPLES, sizeof(float));
    float *to_full = omf_calloc(LATENCY_SAMPLES, sizeof(float));
    int n = 0;
    for(int s = 0; s < LATENCY_SAMPLES && end > start; s++) {
        const uint64_t press = start + (end - start) * (uint64_t)s / LATENCY_SAMPLES;
        // The key reaches the keyboard state at the next poll, and the game at the next dynamic tick after that.
        const int poll = first_at_or_after(bench_polls, bench_poll_count, press);
        if(poll >= bench_poll_count) {
            continue;
        }
        const int tick = first_at_or_after(bench_ticks, (int)bench_tick_count, bench_polls[poll]);
        if(tick >= (int)bench_tick_count) {
            continue;
        }
        // The first frame with that tick shows the first change. An interpolated frame shows the tick fully only
        // once it is drawn towards the next tick.
        const uint32_t tick_number = (uint32_t)tick + 1;
        const int first = first_frame_with_tick(tick_number);
        int full = first;
        while(full < bench_frame_count && bench_frames[full].tick == tick_number && bench_frames[full].interpolated) {
            full++;
        }
        if(full >= bench_frame_count) {
            continue;
        }
        to_tick[n] = (float)perf_to_ms(bench_ticks[tick] - press);
        to_first[n] = (float)perf_to_ms(bench_frames[first].present - press);
        to_full[n] = (float)perf_to_ms(bench_frames[full].present - press);
        n++;
    }
    if(n > 0) {
        const char *names[] = {"key to dynamic tick", "key to first change on screen", "key to full change on screen"};
        float *values[] = {to_tick, to_first, to_full};
        for(int i = 0; i < 3; i++) {
            const benchmark_stats s = get_stats(values[i], n);
            char line[256];
            snprintf(line, sizeof(line),
                     "Latency, %s: avg %.2f ms, median %.2f ms, 95%% %.2f ms, 99%% %.2f ms, max %.2f ms", names[i],
                     s.avg, s.median, s.p95, s.p99, s.max);
            benchmark_print(line);
        }
    }
    omf_free(to_tick);
    omf_free(to_first);
    omf_free(to_full);
}

static void engine_benchmark_report(void) {
    if(bench_frames == NULL) {
        return;
    }
    const int n = bench_frame_count - BENCHMARK_WARMUP_FRAMES - 1;
    if(n > 0) {
        float *ms = omf_calloc(n, sizeof(float));
        for(int i = 0; i < n; i++) {
            const benchmark_frame *frame = &bench_frames[BENCHMARK_WARMUP_FRAMES + i];
            ms[i] = (float)perf_to_ms(frame[1].present - frame[0].present);
        }
        const benchmark_stats s = get_stats(ms, n);
        char line[256];
        snprintf(line, sizeof(line),
                 "Benchmark: %d frames, %.1f FPS, frame time avg %.2f ms, median %.2f ms, 95%% %.2f ms, 99%% %.2f ms, "
                 "max %.2f ms, std dev %.3f ms",
                 n, 1000.0 / s.avg, s.avg, s.median, s.p95, s.p99, s.max, s.stddev);
        benchmark_print(line);
        omf_free(ms);
        engine_benchmark_latency();
    }
    omf_free(bench_frames);
    omf_free(bench_polls);
    omf_free(bench_ticks);
    bench_frame_count = 0;
    bench_poll_count = 0;
    bench_tick_count = 0;
}

void save_palette_shot(void) {
    char *time = format_time();
    char *filename = omf_malloc(256);
    snprintf(filename, 256, "debug_palette_%s_%d.png", time, debug_palette_number++);
    path tmp;
    path_from_c(&tmp, filename);
    vga_state_debug_screenshot(&tmp);
    log_info("Palette saved: %s", path_c(&tmp));
    omf_free(filename);
    omf_free(time);
}

void save_rec(game_state *gs) {
    char *time = format_time();
    path filename = get_snapshot_rec_filename(time);
    sd_rec_finish(gs->rec, gs->tick);
    sd_rec_save(gs->rec, &filename);
    log_info("REC saved: %s", path_c(&filename));
    omf_free(time);
}

// F7: the HD art viewer for the HAR of player 1 in an arena, or for the scene shown. The game stands still meanwhile.
static void open_art_viewer(game_state *gs, const engine_init_flags *init_flags) {
    const int scene_id = game_state_get_scene(gs)->id;
    unsigned int resource;
    if(scene_id >= SCENE_ARENA0 && scene_id <= SCENE_ARENA4) {
        const game_player *p1 = game_state_get_player(gs, 0);
        const unsigned har = p1->pilot != NULL && p1->pilot->har_id <= AF_NOVA - AF_JAGUAR ? p1->pilot->har_id : 0;
        resource = AF_JAGUAR + har;
    } else if(scene_id >= SCENE_INTRO && scene_id <= SCENE_ARENA4) {
        resource = BK_INTRO + (unsigned)(scene_id - SCENE_INTRO);
    } else {
        return;
    }
    vga_state_push_palette();
    art_viewer_run(get_resource_file(resource), &init_flags->viewer_art, NULL);
    vga_state_pop_palette();
}

void engine_run(const engine_init_flags *init_flags) {
    SDL_Event e;
    int debugger_proceed = 0;

    // if mouse_visible_ticks <= 0, hide mouse
    uint64_t mouse_visible_ticks = 1000;

    log_info(" --- BEGIN GAME LOG ---");
    if(init_flags->viewer[0] != '\0') {
        // The HD art viewer instead of the game
        art_viewer_run(init_flags->viewer, &init_flags->viewer_art, &init_flags->viewer_shot);
        return;
    }
    hazard_check_on = init_flags->hazard_check;
    hud_check_on = init_flags->hud_check;
    hazard_check_cursor = presentation_events_cursor();

    // Game start timeout.
    // Wait a moment so that people are mentally prepared
    // (with the recording software on) for the game to start :)
    if(!settings_get()->video.crossfade_on) {
        start_timeout = 0;
    }
    while(start_timeout > 0) {
        start_timeout--;
        while(SDL_PollEvent(&e)) {
            if(e.type == SDL_QUIT) {
                return;
            }
        }
        unsigned framebuffer_options = 0;
        video_render_prepare(framebuffer_options);
        video_render_finish();
    }

    // apply volume settings
    audio_set_sound_volume(settings_get()->sound.sound_vol / 10.0f);

    // Set up game
    game_state *gs = omf_calloc(1, sizeof(game_state));
    if(game_state_create(gs, init_flags)) {
        game_state_free(gs);
        omf_free(gs);
        return;
    }

    // Game loop
    uint64_t frame_start = time_ms(); // Set game tick timer
    // Wall time for the tick scheduler is counted with the performance counter, in whole ms; the rest is carried to
    // the next frame, so that no time is lost, and it gives the fraction of a ms for snapshot interpolation.
    const uint64_t perf_per_ms = SDL_GetPerformanceFrequency() >= 1000 ? SDL_GetPerformanceFrequency() / 1000 : 1;
    uint64_t perf_last = SDL_GetPerformanceCounter();
    uint64_t perf_carry = 0;
    int dynamic_wait = 0;
    int static_wait = 0;
    while(run && game_state_is_running(gs)) {
        // Handle events
        bool check_fs;
        engine_benchmark_poll(init_flags);
        while(SDL_PollEvent(&e)) {
            // Handle other events
            switch(e.type) {
                case SDL_QUIT:
                    run = 0;
                    break;
                case SDL_KEYDOWN:
                    if(e.key.keysym.sym == SDLK_F1) {
                        video_schedule_screenshot(save_screenshot);
                    }
                    if(e.key.keysym.sym == SDLK_F2) {
                        save_palette_shot();
                    }
                    if(e.key.keysym.sym == SDLK_F3) {
                        if(gs->rec) {
                            save_rec(gs);
                        }
                    }
                    if(e.key.keysym.sym == SDLK_F9) {
                        video_draw_atlas(true);
                    }
                    if(e.key.keysym.sym == SDLK_F10) {
                        video_draw_atlas(false);
                    }
                    if(e.key.keysym.sym == SDLK_F5) {
                        gs->visual_debugger = !gs->visual_debugger;
                    }
                    if(gs->visual_debugger && !console_window_is_open() && e.key.keysym.sym == SDLK_SPACE) {
                        dynamic_wait += 20;
                        static_wait += 20;
                    } else if(gs->visual_debugger && !console_window_is_open() &&
                              (e.key.keysym.sym >= SDLK_1 && e.key.keysym.sym <= SDLK_9)) {
                        debugger_proceed = 1 + e.key.keysym.sym - SDLK_1;
                    }
                    if(!console_window_is_open() && e.key.keysym.sym == SDLK_BACKSPACE) {
                        if(game_state_get_player(gs, 0)->ctrl->type == CTRL_TYPE_REC) {
                            controller_rewind(game_state_get_player(gs, 0)->ctrl);
                            controller_rewind(game_state_get_player(gs, 1)->ctrl);
                            // check if we need to replace the game state
                            engine_check_and_replace_game_state(&gs);
                            gs->visual_debugger = true;
                        }
                    }
                    if(e.key.keysym.sym == SDLK_F6) {
                        gs->debugger_render = !gs->debugger_render;
                    }
                    if(e.key.keysym.sym == SDLK_F7 && !is_netplay(gs) && !console_window_is_open() && video_has_hud()) {
                        open_art_viewer(gs, init_flags);
                        perf_last = SDL_GetPerformanceCounter(); // the viewer's time does not count
                    }
                    break;
                case SDL_JOYDEVICEADDED:
                    joystick_deviceadded(e.jdevice.which);
                    break;
                case SDL_JOYDEVICEREMOVED:
                    joystick_deviceremoved(e.jdevice.which);
                    break;
                case SDL_MOUSEMOTION:
                    mouse_visible_ticks = 1000;
                    SDL_ShowCursor(1);
                    break;
                case SDL_WINDOWEVENT:
                    switch(e.window.event) {
                        case SDL_WINDOWEVENT_MINIMIZED:
                            log_debug("MINIMIZED");
                            enable_screen_updates = 0;
                            break;
                        case SDL_WINDOWEVENT_HIDDEN:
                            log_debug("HIDDEN");
                            enable_screen_updates = 0;
                            break;
                        case SDL_WINDOWEVENT_MAXIMIZED:
                            log_debug("MAXIMIZED");
                            enable_screen_updates = 1;
                            break;
                        case SDL_WINDOWEVENT_RESTORED:
                            video_get_state(NULL, NULL, &check_fs, NULL, NULL, NULL);
                            if(check_fs) {
                                video_reinit_renderer();
                            }
                            log_debug("RESTORED");
                            enable_screen_updates = 1;
                            break;
                        case SDL_WINDOWEVENT_SHOWN:
                            enable_screen_updates = 1;
                            log_debug("SHOWN");
                            break;
                    }
                    break;
            }

            // Console events
            if(e.type == SDL_KEYDOWN) {
                if(console_window_is_open() &&
                   (e.key.keysym.scancode == SDL_SCANCODE_GRAVE || e.key.keysym.sym == SDLK_BACKQUOTE ||
                    e.key.keysym.sym == SDLK_TAB || e.key.keysym.sym == SDLK_ESCAPE)) {
                    console_window_close();
                    continue;
                } else if(e.key.keysym.sym == SDLK_TAB || e.key.keysym.sym == SDLK_BACKQUOTE ||
                          e.key.keysym.scancode == SDL_SCANCODE_GRAVE) {
                    console_window_open();
                    continue;
                }
            }

            // If console windows is open, pass events to console.
            // Otherwise to the objects.
            if(console_window_is_open()) {
                console_event(gs, &e);
            } else {
                game_state_handle_event(gs, &e);
            }
        }

        // hide mouse after n ticks
        if(mouse_visible_ticks > 0) {
            mouse_visible_ticks -= time_ms() - frame_start;
            if(mouse_visible_ticks <= 0) {
                SDL_ShowCursor(0);
            }
        }

        // Render scene
        const uint64_t perf_now = SDL_GetPerformanceCounter();
        perf_carry += perf_now - perf_last;
        perf_last = perf_now;
        uint64_t frame_dt = perf_carry / perf_per_ms;
        perf_carry -= frame_dt * perf_per_ms;
        frame_start = time_ms();
        if(gs->visual_debugger) {
            dynamic_wait = 0;
            static_wait = 0;
            console_tick(gs);
        } else {
            dynamic_wait += frame_dt;
            static_wait += frame_dt;
        }

        // drop ticks if it's been too long since they were due
        dynamic_wait = min2(dynamic_wait, TICK_EXPIRY_MS);
        static_wait = min2(static_wait, TICK_EXPIRY_MS);

        // --scene-tour: one static and one dynamic tick per frame whatever the wall clock says, so that every capture
        // shows the same state on every run.
        if(init_flags->scene_tour_ticks > 0 && !gs->visual_debugger) {
            dynamic_wait = game_state_ms_per_dyntick(gs);
            static_wait = STATIC_TICKS;
        }

        // In warp mode, allow more ticks to happen per vsync period.
        bool has_dynamic = true;
        bool has_static = true;
        int tick_limit = MAX_TICKS_PER_FRAME;
        do {
            int dyntick_ms = game_state_ms_per_dyntick(gs);
            if(debugger_proceed > 0) {
                dynamic_wait += dyntick_ms;
                static_wait += STATIC_TICKS;
                debugger_proceed--;
            }

            // Tick static features. This is a fixed with-rate tick, and is meant for running things
            // that are not dependent on game speed (such as menus).
            has_static = static_wait >= STATIC_TICKS;
            if(has_static) {
                game_state_static_tick(gs, false);
                // check if we need to replace the game state
                engine_check_and_replace_game_state(&gs);
                engine_scene_tour(gs, init_flags, false);
                console_tick(gs);
                osd_tick();
                static_wait -= STATIC_TICKS;
            }

            // Tick dynamic features. This is a dynamically changing tick, and it depends on things such as
            // hit-pause, hit slowdown and game-speed slider. It is meant for ticking everything that has to do
            // with the actual gameplay stuff.
            has_dynamic = dynamic_wait >= dyntick_ms;
            if(has_dynamic) {
                engine_benchmark_tick(init_flags);
                engine_rollback_record(gs);
                game_state_dynamic_tick(gs, false);
                // check if we need to replace the game state
                engine_check_and_replace_game_state(&gs);
                engine_rollback_test(&gs, init_flags);
                engine_snapshot_tick(gs);
                engine_take_test_screenshots(gs, init_flags);
                engine_scene_tour(gs, init_flags, true);
                dynamic_wait -= dyntick_ms;
                if(gs->delay > 0) {
                    log_debug("applying delay %d", gs->delay);
                    time_sleep_ms(4);
                    gs->delay--;
                    dynamic_wait -= 4;
                }
            }

            // Ensure any pending palette changes are handled after any ticks are made.
            if(has_dynamic || has_static) {
                game_state_palette_transform(gs);
                vga_state_render();
            }
        } while(tick_limit-- && (has_dynamic || has_static));

        // Do the actual video rendering jobs
        if(enable_screen_updates) {
            // How far the time is towards the next dynamic tick. Not while stepping with the visual debugger, or in
            // the scene tour, which draws exactly one tick per frame.
            float alpha = 1.0f;
            if(!gs->visual_debugger && init_flags->scene_tour_ticks == 0) {
                const double wait_ms = dynamic_wait + (double)perf_carry / (double)perf_per_ms;
                alpha = clampf((float)(wait_ms / game_state_ms_per_dyntick(gs)), 0.0f, 1.0f);
            }
            const bool interpolated = engine_render_game(gs, alpha);
            if(gs->debugger_render) {
                game_state_debug(gs);
            }
            osd_render();
            console_render();
            video_render_finish();
            engine_benchmark_frame(init_flags, interpolated);
        } else {
            // If screen updates are disabled, then wait
            time_sleep_ms(1);
        }
    }

    // Free scene object. A rollback test's saved state shares data with it: free that first.
    rollback_drop_base();
    game_state_free(gs);
    omf_free(gs);
    engine_benchmark_report();
    if(init_flags->rollback_test > 0) {
        log_info("Rollback test: %llu rollbacks, %llu ticks run again, %llu mismatches",
                 (unsigned long long)rollback_count, (unsigned long long)rollback_ticks,
                 (unsigned long long)rollback_mismatches);
    }
    if(hazard_check_on) {
        log_info("Hazard check: %llu hazard hits, %llu where a hazard is drawn, %llu elsewhere, hazards drawn in %llu "
                 "ticks",
                 (unsigned long long)hazard_check_hits, (unsigned long long)hazard_check_seen,
                 (unsigned long long)(hazard_check_hits - hazard_check_seen), (unsigned long long)hazard_check_ticks);
    }
    if(hud_check_on) {
        log_info("HUD check: %llu ticks with a HUD, %llu HUDs checked, %llu mismatches",
                 (unsigned long long)hud_check_ticks, (unsigned long long)hud_check_frames,
                 (unsigned long long)hud_check_mismatches);
    }
    const effects_stats *fx = effects_get_stats();
    if(fx->bursts > 0) {
        log_info("Effects: %llu bursts (%llu started late), %llu events after a rollback already shown, %llu bursts "
                 "cancelled, %llu particles not drawn",
                 (unsigned long long)fx->bursts, (unsigned long long)fx->late, (unsigned long long)fx->matched,
                 (unsigned long long)fx->cancelled, (unsigned long long)fx->dropped);
    }
    if(interpolation_stats.frames > 0) {
        log_info("Interpolation: %llu frames drawn between two ticks; %llu objects moved, %llu new, %llu jumped "
                 "more than %d units; %llu frames drawn as the last tick (scene change, rewind)",
                 (unsigned long long)interpolation_stats.frames, (unsigned long long)interpolation_stats.moved,
                 (unsigned long long)interpolation_stats.new_objects, (unsigned long long)interpolation_stats.teleports,
                 INTERP_TELEPORT_UNITS, (unsigned long long)interpolation_stats.reset_frames);
    }

    log_info(" --- END GAME LOG ---");
}

void engine_close(void) {
    hud_fx_close();
    osd_close();
    console_close();
    altpals_close();
    fonts_close();
    lang_close();
    sounds_loader_close();
    audio_close();
    video_close();
    vga_state_close();
    modmanager_shutdown();
    effects_trace_close();
    presentation_trace_close();
    state_trace_close();
    log_info("Engine deinit successful.");
}
