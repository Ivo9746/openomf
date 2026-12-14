#include "engine.h"
#include "audio/audio.h"
#include "console/console.h"
#include "controller/controller.h"
#include "formats/altpal.h"
#include "formats/rec.h"
#include "game/game_player.h"
#include "game/game_state.h"
#include "game/gui/osd/osd.h"
#include "game/presentation/presentation_trace.h"
#include "game/presentation/render_snapshot.h"
#include "game/protos/scene.h"
#include "game/utils/settings.h"
#include "game/utils/state_trace.h"
#include "platform/time.h"
#include "resources/languages.h"
#include "resources/modmanager.h"
#include "resources/resource_paths.h"
#include "resources/resource_files.h"
#include "resources/sounds_loader.h"
#include "utils/allocator.h"
#include "utils/c_array_util.h"
#include "utils/log.h"
#include "utils/miscmath.h"
#include "utils/png_writer.h"
#include "utils/time_fmt.h"
#include "video/hd_pack.h"
#include "video/vga_state.h"
#include "video/video.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>

#define MAX_TICKS_PER_FRAME 10
#define TICK_EXPIRY_MS 100

static int run = 0;
static int start_timeout = 30;
static int enable_screen_updates = 1;
static int debug_palette_number = 0;
static render_snapshot_buffer snapshots;

int engine_init(const engine_init_flags *init_flags) {
    const settings *setting = settings_get();

    const int w = init_flags->window_w > 0 ? init_flags->window_w : setting->video.screen_w;
    const int h = init_flags->window_h > 0 ? init_flags->window_h : setting->video.screen_h;
    const int fs = setting->video.fullscreen;
    const int vsync = setting->video.vsync;
    const int aspect = setting->video.aspect;
    const int fb_scale = setting->video.fb_scale;
    const int scaling_mode = setting->video.scaling_mode;
    const int framerate_limit = setting->video.framerate_limit;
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

    // HD renderer: the pack from --hd-pack, else from the settings, else the "hd" folder in the resource folder.
    path hd_dir;
    if(path_is_set(&init_flags->hd_pack)) {
        hd_dir = init_flags->hd_pack;
    } else if(setting->video.hd_pack != NULL && strlen(setting->video.hd_pack) > 0) {
        path_from_c(&hd_dir, setting->video.hd_pack);
    } else {
        hd_dir = get_resource_dir();
        path_append(&hd_dir, "hd");
    }
    hd_pack_configure(path_c(&hd_dir), setting->video.hd_art != 0, init_flags->hd_render_height);
    hd_pack_configure_widescreen(init_flags->widescreen || setting->video.widescreen != 0);

    // Initialize everything.
    video_scan_renderers();
    audio_scan_backends();
    if(!video_init(renderer, w, h, fs, vsync, aspect, framerate_limit, fb_scale, scaling_mode)) {
        goto exit_0;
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

// Copy what the finished dynamic tick left to draw
static void engine_snapshot_tick(game_state *gs) {
    const size_t allocations = omf_allocation_count();
    render_snapshot_buffer_advance(&snapshots, gs);
    presentation_trace_add_allocations(omf_allocation_count() - allocations);
    presentation_trace_tick(gs, render_snapshot_buffer_current(&snapshots));
}

// Draws the game from the current snapshot. The caller may draw more on top, and must call video_render_finish().
static void engine_render_game(game_state *gs) {
    const size_t allocations = omf_allocation_count();
    render_snapshot_buffer_refresh(&snapshots, gs);
    presentation_trace_add_allocations(omf_allocation_count() - allocations);

    const render_snapshot *snapshot = render_snapshot_buffer_current(&snapshots);
    video_move_target(snapshot->shake_x, snapshot->shake_y);
    video_render_prepare(game_state_get_framebuffer_options(gs));
    game_state_render_snapshot(gs, snapshot);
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
        engine_render_game(gs);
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
    engine_render_game(gs);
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

// --benchmark: time between finished frames.
#define BENCHMARK_MAX_FRAMES (1 << 18)
#define BENCHMARK_WARMUP_FRAMES 60
static float *benchmark_ms = NULL;
static int benchmark_frames = 0;
static uint64_t benchmark_last = 0;

static void engine_benchmark_frame(const engine_init_flags *init_flags) {
    if(!init_flags->benchmark) {
        return;
    }
    const uint64_t now = SDL_GetPerformanceCounter();
    if(benchmark_ms == NULL) {
        benchmark_ms = omf_calloc(BENCHMARK_MAX_FRAMES, sizeof(float));
    } else if(benchmark_frames < BENCHMARK_MAX_FRAMES) {
        const double ms = (double)(now - benchmark_last) * 1000.0 / (double)SDL_GetPerformanceFrequency();
        benchmark_ms[benchmark_frames++] = (float)ms;
    }
    benchmark_last = now;
}

static int compare_floats(const void *a, const void *b) {
    const float fa = *(const float *)a;
    const float fb = *(const float *)b;
    return (fa > fb) - (fa < fb);
}

static void engine_benchmark_report(void) {
    if(benchmark_ms == NULL) {
        return;
    }
    const int n = benchmark_frames - BENCHMARK_WARMUP_FRAMES;
    if(n > 0) {
        float *ms = benchmark_ms + BENCHMARK_WARMUP_FRAMES;
        double total = 0;
        for(int i = 0; i < n; i++) {
            total += ms[i];
        }
        qsort(ms, (size_t)n, sizeof(float), compare_floats);
        const double avg = total / n;
        char line[256];
        snprintf(line, sizeof(line),
                 "Benchmark: %d frames, %.1f FPS, frame time avg %.2f ms, median %.2f ms, 95%% %.2f ms, 99%% %.2f ms, "
                 "max %.2f ms",
                 n, 1000.0 / avg, avg, ms[n / 2], ms[(int)(n * 0.95)], ms[(int)(n * 0.99)], ms[n - 1]);
        log_info("%s", line);
        printf("%s\n", line);
    }
    omf_free(benchmark_ms);
    benchmark_frames = 0;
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

void engine_run(const engine_init_flags *init_flags) {
    SDL_Event e;
    int debugger_proceed = 0;

    // if mouse_visible_ticks <= 0, hide mouse
    uint64_t mouse_visible_ticks = 1000;

    log_info(" --- BEGIN GAME LOG ---");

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
    int dynamic_wait = 0;
    int static_wait = 0;
    while(run && game_state_is_running(gs)) {
        // Handle events
        bool check_fs;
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
        uint64_t frame_dt = time_ms() - frame_start;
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
                game_state_dynamic_tick(gs, false);
                // check if we need to replace the game state
                engine_check_and_replace_game_state(&gs);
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
            engine_render_game(gs);
            if(gs->debugger_render) {
                game_state_debug(gs);
            }
            osd_render();
            console_render();
            video_render_finish();
            engine_benchmark_frame(init_flags);
        } else {
            // If screen updates are disabled, then wait
            time_sleep_ms(1);
        }
    }

    // Free scene object
    game_state_free(gs);
    omf_free(gs);
    engine_benchmark_report();

    log_info(" --- END GAME LOG ---");
}

void engine_close(void) {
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
    presentation_trace_close();
    state_trace_close();
    log_info("Engine deinit successful.");
}
