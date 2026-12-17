#include "controller/joystick.h"
#include "engine.h"
#include "game/common_defines.h"
#include "game/game_state.h"
#include "game/utils/first_run.h"
#include "game/utils/settings.h"
#include "game/utils/version.h"
#include "platform/time.h"
#include "resources/resource_files.h"
#include "resources/resource_paths.h"
#include "resources/sgmanager.h"
#include "utils/allocator.h"
#include "utils/c_array_util.h"
#include "utils/c_string_util.h"
#include "utils/log.h"
#include "utils/msgbox.h"
#include "utils/random.h"
#include "video/video.h"

#include <enet/enet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(USE_ARGTABLE)
#include <argtable3.h>
#endif

#ifndef SHA1_HASH
static const char *git_sha1_hash = "";
#else
static const char *git_sha1_hash = SHA1_HASH;
#endif

int main(int argc, char *argv[]) {
    // Set up initial state for misc things
    char *ip = NULL;
    char *lobbyaddr = NULL;
    char *oldlobbyaddr = NULL;
    char *trace_file = NULL;
    int retval = 1;
    unsigned short connect_port = 0;
    unsigned short listen_port = 0;
    engine_init_flags init_flags;

    memset(&init_flags, 0, sizeof(init_flags));
    init_flags.speed = -1;
    init_flags.screenshot_alpha = 1.0f;
    init_flags.fps_limit = -1;
    init_flags.particles = -1;
    init_flags.screen_shake = -1;
    init_flags.lighting = -1;
    init_flags.shadows = -1;
    init_flags.bloom = -1;
    init_flags.parallax = -1;
    init_flags.ambient = -1;
    init_flags.hud = -1;

#if defined(USE_ARGTABLE)
    struct arg_lit *help = arg_lit0("h", "help", "print this help and exit");
    struct arg_lit *vers = arg_lit0("v", "version", "print version information and exit");
    struct arg_lit *listen = arg_lit0("l", "listen", "Start a network game server");
    struct arg_lit *lobby = arg_lit0(NULL, "lobby", "Enter network game lobby");
    struct arg_str *lobbyarg =
        arg_str0(NULL, "lobby-addr", "<lobby server>", "Use <lobby server> as the lobby address to connect to");
    struct arg_str *connect = arg_str0("c", "connect", "<host>", "Connect to a remote game");
    struct arg_str *force_audio_backend =
        arg_str0(NULL, "force-audio-backend", "<force-audio-backend>", "Force an audio backend to use");
    struct arg_str *force_renderer = arg_str0(NULL, "force-renderer", "<force-renderer>", "Force a renderer to use");
    struct arg_str *trace = arg_str0("t", "trace", "<file>", "Trace netplay events to file");
    struct arg_int *port = arg_int0("p", "port", "<port>", "Port to connect or listen (default: 2097)");
    struct arg_file *play = arg_filen("P", "play", "<file>", 0, 999, "Play an existing recfile");
    struct arg_file *play_description = arg_filen(NULL, "play-description", "<description>", 0, 999,
                                                  "Descriptions for the played recfiles (for rectests)");
    struct arg_file *rec = arg_file0("R", "rec", "<file>", "Record a new recfile");
    struct arg_lit *warp = arg_lit0(NULL, "warp", "run the game at warp speed");
    struct arg_int *speed = arg_int0(NULL, "speed", "<speed>", "game speed to use: 1-10");
    struct arg_str *log_level = arg_str0(NULL, "log-level", "<level>", "Log level (TRACE, DEBUG, INFO, WARN, ERROR)");
    struct arg_str *trace_channels = arg_str0(NULL, "log-trace", "<channels>",
                                              "Comma-separated log channels to enable "
                                              "(ai,rec)");
    struct arg_int *seed = arg_int0(NULL, "seed", "<n>", "Seed the random number generators with <n> (tests)");
    struct arg_file *state_trace =
        arg_file0(NULL, "state-trace", "<file>", "Write per-tick simulation state hashes to <file> (tests)");
    struct arg_file *presentation_trace = arg_file0(NULL, "presentation-trace", "<file>",
                                                    "Write presentation events and HUD values to <file> (tests)");
    struct arg_int *demo_soak =
        arg_int0(NULL, "demo-soak", "<n>", "Play <n> AI-vs-AI demo matches, then exit (determinism soak test)");
    struct arg_int *demo_soak_har =
        arg_int0(NULL, "demo-soak-har", "<id>",
                 "With --demo-soak: player 1 always uses HAR <id>, player 2 cycles through all HARs (tests)");
    struct arg_int *screenshot_at = arg_intn(NULL, "screenshot-at", "<tick>", 0, MAX_TEST_SCREENSHOTS,
                                             "Capture the screen right after this arena tick (tests)");
    struct arg_file *screenshot_dir =
        arg_file0(NULL, "screenshot-dir", "<dir>", "Folder for --screenshot-at and --scene-tour captures (tests)");
    struct arg_int *scene_tour = arg_int0(NULL, "scene-tour", "<ticks>",
                                          "Show every scene for <ticks> menu ticks, capture it, then exit (tests)");
    struct arg_lit *benchmark =
        arg_lit0(NULL, "benchmark", "Measure frame times and print them when the game exits (benchmarks)");
    struct arg_file *hd_pack =
        arg_file0(NULL, "hd-pack", "<dir>", "Compiled HD pack folder for the OpenGL3-HD renderer");
    struct arg_int *hd_render_height =
        arg_int0(NULL, "hd-render-height", "<pixels>", "OpenGL3-HD: draw the HD layer at this height (benchmarks)");
    struct arg_lit *widescreen =
        arg_lit0(NULL, "widescreen", "OpenGL3-HD: widescreen arenas, whatever the setting says");
    struct arg_str *window = arg_str0(NULL, "window", "<w>x<h>", "Window size, whatever the settings say (tests)");
    struct arg_lit *no_interpolation =
        arg_lit0(NULL, "no-interpolation", "OpenGL3-HD: draw the latest tick only, whatever the setting says");
    struct arg_dbl *screenshot_alpha = arg_dbl0(NULL, "screenshot-alpha", "<0..1>",
                                                "Draw test captures this far between two ticks (tests, OpenGL3-HD)");
    struct arg_int *fps_limit =
        arg_int0(NULL, "fps-limit", "<fps>", "Frame rate limit, whatever the settings say; 0 = none (benchmarks)");
    struct arg_str *particles =
        arg_str0(NULL, "particles", "<off|on|replace>", "OpenGL3-HD: particles, whatever the setting says");
    struct arg_str *shake =
        arg_str0(NULL, "shake", "<classic|smooth|reduced|off>", "OpenGL3-HD: screen shake, whatever the setting says");
    struct arg_str *lighting =
        arg_str0(NULL, "lighting", "<off|on>", "OpenGL3-HD: arena light and the light of effects, over the setting");
    struct arg_str *shadows =
        arg_str0(NULL, "shadows", "<classic|soft>", "OpenGL3-HD: shadows, whatever the setting says");
    struct arg_str *bloom = arg_str0(NULL, "bloom", "<off|low|high>", "OpenGL3-HD: glow, whatever the setting says");
    struct arg_str *parallax =
        arg_str0(NULL, "parallax", "<off|on>", "OpenGL3-HD: background layers move by depth, over the setting");
    struct arg_str *ambient =
        arg_str0(NULL, "ambient", "<off|low|high>", "OpenGL3-HD: arena ambience and hazard glow, over the setting");
    struct arg_lit *hazard_check =
        arg_lit0(NULL, "hazard-check", "Check that hazard hits happen where a hazard is drawn (regression tests)");
    struct arg_str *hud = arg_str0(NULL, "hud", "<classic|hd>", "OpenGL3-HD: the fight HUD, whatever the setting says");
    struct arg_lit *hud_check =
        arg_lit0(NULL, "hud-check", "Check every tick that the HD HUD shows the game state (regression tests)");
    struct arg_file *effects_trace =
        arg_file0(NULL, "effects-trace", "<file>", "Log the effects started and cancelled (regression tests)");
    struct arg_int *rollback_test = arg_int0(NULL, "rollback-test", "<ticks>",
                                             "REC playback: every <ticks> ticks, go back as many and run them again "
                                             "(regression tests)");
    struct arg_str *viewer = arg_str0(NULL, "viewer", "<file[,move=N,frame=N,...]>",
                                      "OpenGL3-HD: the HD art viewer for a HAR or scene file, instead of the game");
    struct arg_file *viewer_art =
        arg_file0(NULL, "viewer-art", "<dir>", "Viewer: source HD pack (PNG files) to check the art against");
    struct arg_file *viewer_shot =
        arg_file0(NULL, "viewer-shot", "<file>", "Viewer: save one screenshot to this file and exit (tests)");
    struct arg_end *end = arg_end(30);
    void *argtable[] = {help,
                        vers,
                        listen,
                        lobby,
                        lobbyarg,
                        connect,
                        force_audio_backend,
                        force_renderer,
                        trace,
                        port,
                        play,
                        play_description,
                        rec,
                        warp,
                        speed,
                        log_level,
                        trace_channels,
                        seed,
                        state_trace,
                        presentation_trace,
                        demo_soak,
                        demo_soak_har,
                        screenshot_at,
                        screenshot_dir,
                        scene_tour,
                        benchmark,
                        hd_pack,
                        hd_render_height,
                        widescreen,
                        window,
                        no_interpolation,
                        screenshot_alpha,
                        fps_limit,
                        particles,
                        shake,
                        lighting,
                        shadows,
                        bloom,
                        parallax,
                        ambient,
                        hazard_check,
                        hud,
                        hud_check,
                        effects_trace,
                        rollback_test,
                        viewer,
                        viewer_art,
                        viewer_shot,
                        end};
    const char *progname = "openomf";

    // Make sure everything got allocated
    if(arg_nullcheck(argtable) != 0) {
        fprintf(stderr, "Error: insufficient memory\n");
        err_msgbox("Error: insufficient memory");
        return 1;
    }

    // Parse arguments
    int nerrors = arg_parse(argc, argv, argtable);

    // Handle help & version
    if(help->count > 0) {
        fprintf(stderr, "Usage: %s", progname);
        arg_print_syntax(stderr, argtable, "\n");
        fprintf(stderr, "\nArguments:\n");
        arg_print_glossary(stderr, argtable, "%-25s %s\n");
        goto exit_0;
    }
    if(vers->count > 0) {
        printf("OpenOMF v%s, HD remaster build %s (unofficial)\n", get_version_string(), get_hd_edition_string());
        printf("Source available at https://github.com/omf2097/ under MIT License\n");
        printf("(C) 2097 Tuomas Virtanen, Andrew Thompson, Hunter and others\n");
        goto exit_0;
    }

    // Handle errors
    if(nerrors > 0) {
        arg_print_errors(stderr, end, progname);
        fprintf(stderr, "Try '%s --help' for more information.\n", progname);
        retval = 1;
        goto exit_0;
    }

    if(lobbyarg->count > 0) {
        lobbyaddr = omf_strdup(lobbyarg->sval[0]);
    }

    // Check other flags
    if(connect->count > 0) {
        init_flags.net_mode = NET_MODE_CLIENT;
        connect_port = 2097;
        ip = omf_strdup(connect->sval[0]);
        if(port->count > 0) {
            connect_port = port->ival[0] & 0xFFFF;
        }
    } else if(listen->count > 0) {
        init_flags.net_mode = NET_MODE_SERVER;
        listen_port = 2097;
    } else if(lobby->count > 0) {
        init_flags.net_mode = NET_MODE_LOBBY;
    } else if(play->count > 0) {
        if(play_description->count > 0 && play->count != play_description->count) {
            fprintf(stderr, "Mismatched number of --play and --play-description options provided!");
            goto exit_0;
        }
        init_flags.playback = play->count;
        init_flags.rec_files = omf_calloc(play->count, sizeof(path));
        for(int i = 0; i < play->count; i++) {
            path_from_c(&init_flags.rec_files[i], play->filename[i]);
        }

        if(play_description->count > 0) {
            init_flags.rec_file_descriptions = omf_calloc(play_description->count, sizeof(str));
            for(int i = 0; i < play->count; i++) {
                str_from_c(&init_flags.rec_file_descriptions[i], play_description->filename[i]);
            }
        }

    } else if(rec->count > 0) {
        init_flags.record = 1;
        init_flags.rec_files = omf_malloc(1 * sizeof(path));
        path_from_c(&init_flags.rec_files[0], rec->filename[0]);
    }

    if(warp->count > 0) {
        init_flags.warpspeed = 1;
    }

    if(speed->count > 0) {
        init_flags.speed = speed->ival[0];
    }

    if(force_renderer->count > 0) {
        strncpy_or_truncate(init_flags.force_renderer, force_renderer->sval[0], sizeof(init_flags.force_renderer));
        init_flags.exit_rec_on_assert_fail = strcmp(init_flags.force_renderer, "NULL") == 0;
    }
    if(force_audio_backend->count > 0) {
        strncpy_or_truncate(init_flags.force_audio_backend, force_audio_backend->sval[0],
                            sizeof(init_flags.force_audio_backend));
    }

    if(port->count > 0) {
        listen_port = port->ival[0] & 0xFFFF;
    }

    if(trace->count > 0) {
        trace_file = omf_strdup(trace->sval[0]);
    }

    if(seed->count > 0) {
        init_flags.has_seed = true;
        init_flags.seed = (uint32_t)seed->ival[0];
    }
    if(state_trace->count > 0) {
        path_from_c(&init_flags.state_trace, state_trace->filename[0]);
#ifdef _MSC_VER
        // Automated run: report failed assertions on stderr and exit, instead of waiting in a dialog box
        _set_error_mode(_OUT_TO_STDERR);
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
    }
    if(presentation_trace->count > 0) {
        path_from_c(&init_flags.presentation_trace, presentation_trace->filename[0]);
    }
    if(demo_soak->count > 0) {
        if(demo_soak->ival[0] < 1 || init_flags.playback > 0 || init_flags.net_mode != NET_MODE_NONE) {
            fprintf(stderr, "--demo-soak needs a positive match count and cannot be combined with --play or netplay\n");
            goto exit_0;
        }
        init_flags.demo_matches = (unsigned int)demo_soak->ival[0];
    }
    if(demo_soak_har->count > 0) {
        if(demo_soak->count == 0 || demo_soak_har->ival[0] < 0 || demo_soak_har->ival[0] >= NUMBER_OF_HAR_TYPES) {
            fprintf(stderr, "--demo-soak-har needs --demo-soak and a HAR id from 0 to %d\n", NUMBER_OF_HAR_TYPES - 1);
            goto exit_0;
        }
        init_flags.has_demo_har = true;
        init_flags.demo_har = demo_soak_har->ival[0];
    }
    if(screenshot_at->count > 0) {
        if(screenshot_dir->count == 0) {
            fprintf(stderr, "--screenshot-at needs --screenshot-dir\n");
            goto exit_0;
        }
        path_from_c(&init_flags.screenshot_dir, screenshot_dir->filename[0]);
        for(int i = 0; i < screenshot_at->count; i++) {
            if(screenshot_at->ival[i] < 1) {
                fprintf(stderr, "--screenshot-at ticks start at 1\n");
                goto exit_0;
            }
            init_flags.screenshot_ticks[i] = (uint32_t)screenshot_at->ival[i];
        }
        init_flags.screenshot_count = screenshot_at->count;
    }
    if(scene_tour->count > 0) {
        if(screenshot_dir->count == 0 || scene_tour->ival[0] < 1 || init_flags.playback > 0 ||
           init_flags.demo_matches > 0 || init_flags.net_mode != NET_MODE_NONE) {
            fprintf(stderr, "--scene-tour needs a positive tick count and --screenshot-dir, and cannot be combined "
                            "with --play, --demo-soak or netplay\n");
            goto exit_0;
        }
        path_from_c(&init_flags.screenshot_dir, screenshot_dir->filename[0]);
        init_flags.scene_tour_ticks = scene_tour->ival[0];
    }
    init_flags.benchmark = benchmark->count > 0;
    if(hd_pack->count > 0) {
        path_from_c(&init_flags.hd_pack, hd_pack->filename[0]);
    }
    if(hd_render_height->count > 0) {
        if(hd_render_height->ival[0] < 1 || hd_render_height->ival[0] > 8640) {
            fprintf(stderr, "--hd-render-height must be from 1 to 8640\n");
            goto exit_0;
        }
        init_flags.hd_render_height = hd_render_height->ival[0];
    }
    init_flags.widescreen = widescreen->count > 0;
    if(window->count > 0) {
        int ww = 0, wh = 0;
        char rest = 0;
        if(sscanf(window->sval[0], "%dx%d%c", &ww, &wh, &rest) != 2 || ww < 320 || wh < 200 || ww > 16384 ||
           wh > 16384) {
            fprintf(stderr, "--window needs a size like 1280x720, at least 320x200\n");
            goto exit_0;
        }
        init_flags.window_w = ww;
        init_flags.window_h = wh;
    }
    init_flags.no_interpolation = no_interpolation->count > 0;
    if(screenshot_alpha->count > 0) {
        if(!(screenshot_alpha->dval[0] >= 0.0 && screenshot_alpha->dval[0] <= 1.0)) {
            fprintf(stderr, "--screenshot-alpha must be from 0 to 1\n");
            goto exit_0;
        }
        init_flags.screenshot_alpha = (float)screenshot_alpha->dval[0];
    }
    if(fps_limit->count > 0) {
        if(fps_limit->ival[0] < 0 || fps_limit->ival[0] > 1000) {
            fprintf(stderr, "--fps-limit must be from 0 to 1000\n");
            goto exit_0;
        }
        init_flags.fps_limit = fps_limit->ival[0];
    }
    if(particles->count > 0) {
        const char *names[] = {"off", "on", "replace"};
        for(int i = 0; i < 3; i++) {
            if(strcmp(particles->sval[0], names[i]) == 0) {
                init_flags.particles = i;
            }
        }
        if(init_flags.particles < 0) {
            fprintf(stderr, "--particles must be off, on or replace\n");
            goto exit_0;
        }
    }
    if(shake->count > 0) {
        const char *names[] = {"classic", "smooth", "reduced", "off"};
        for(int i = 0; i < 4; i++) {
            if(strcmp(shake->sval[0], names[i]) == 0) {
                init_flags.screen_shake = i;
            }
        }
        if(init_flags.screen_shake < 0) {
            fprintf(stderr, "--shake must be classic, smooth, reduced or off\n");
            goto exit_0;
        }
    }
    if(lighting->count > 0) {
        const char *names[] = {"off", "on"};
        for(int i = 0; i < 2; i++) {
            if(strcmp(lighting->sval[0], names[i]) == 0) {
                init_flags.lighting = i;
            }
        }
        if(init_flags.lighting < 0) {
            fprintf(stderr, "--lighting must be off or on\n");
            goto exit_0;
        }
    }
    if(shadows->count > 0) {
        const char *names[] = {"classic", "soft"};
        for(int i = 0; i < 2; i++) {
            if(strcmp(shadows->sval[0], names[i]) == 0) {
                init_flags.shadows = i;
            }
        }
        if(init_flags.shadows < 0) {
            fprintf(stderr, "--shadows must be classic or soft\n");
            goto exit_0;
        }
    }
    if(bloom->count > 0) {
        const char *names[] = {"off", "low", "high"};
        for(int i = 0; i < 3; i++) {
            if(strcmp(bloom->sval[0], names[i]) == 0) {
                init_flags.bloom = i;
            }
        }
        if(init_flags.bloom < 0) {
            fprintf(stderr, "--bloom must be off, low or high\n");
            goto exit_0;
        }
    }
    if(parallax->count > 0) {
        if(strcmp(parallax->sval[0], "off") == 0) {
            init_flags.parallax = 0;
        } else if(strcmp(parallax->sval[0], "on") == 0) {
            init_flags.parallax = 1;
        } else {
            fprintf(stderr, "--parallax must be off or on\n");
            goto exit_0;
        }
    }
    if(ambient->count > 0) {
        const char *names[] = {"off", "low", "high"};
        for(int i = 0; i < 3; i++) {
            if(strcmp(ambient->sval[0], names[i]) == 0) {
                init_flags.ambient = i;
            }
        }
        if(init_flags.ambient < 0) {
            fprintf(stderr, "--ambient must be off, low or high\n");
            goto exit_0;
        }
    }
    init_flags.hazard_check = hazard_check->count > 0;
    if(hud->count > 0) {
        if(strcmp(hud->sval[0], "classic") == 0) {
            init_flags.hud = 0;
        } else if(strcmp(hud->sval[0], "hd") == 0) {
            init_flags.hud = 1;
        } else {
            fprintf(stderr, "--hud must be classic or hd\n");
            goto exit_0;
        }
    }
    init_flags.hud_check = hud_check->count > 0;
    if(effects_trace->count > 0) {
        path_from_c(&init_flags.effects_trace, effects_trace->filename[0]);
    }
    if(viewer->count > 0) {
        snprintf(init_flags.viewer, sizeof(init_flags.viewer), "%s", viewer->sval[0]);
    }
    if(viewer_art->count > 0) {
        path_from_c(&init_flags.viewer_art, viewer_art->filename[0]);
    }
    if(viewer_shot->count > 0) {
        path_from_c(&init_flags.viewer_shot, viewer_shot->filename[0]);
    }
    if(rollback_test->count > 0) {
        if(rollback_test->ival[0] < 1 || rollback_test->ival[0] > 300) {
            fprintf(stderr, "--rollback-test must be from 1 to 300\n");
            goto exit_0;
        }
        init_flags.rollback_test = rollback_test->ival[0];
    }
#endif // defined(USE_ARGTABLE)

    // Init log
    log_init();
#if defined(USE_COLORS)
    log_set_colors(true);
#else
    log_set_colors(false);
#endif
#if defined(DEBUGMODE)
    log_add_stderr(LOG_DEBUG, true);
    log_set_level(LOG_DEBUG);
#else
    log_set_level(LOG_INFO); // In release mode, drop debugs.
#endif

#if defined(USE_ARGTABLE)
    if(log_level->count > 0) {
        if(!is_log_level(log_level->sval[0])) {
            fprintf(stderr, "Invalid loging level value %s\n", log_level->sval[0]);
            retval = 1;
            goto exit_0;
        }
        log_set_level(log_level_text_to_enum(log_level->sval[0], LOG_INFO));
    }
    if(trace_channels->count > 0) {
        log_set_channel_filter(log_channels_from_string(trace_channels->sval[0]));
    }
#endif // defined(USE_ARGTABLE)

    // Load file paths
    if(!resource_path_init()) {
        retval = 1;
        goto exit_0;
    }
    resource_path_create_dirs();

    // Initialize logfile writing now that we have the directories.
    const path log_filename = get_log_filename();
    log_add_file(path_c(&log_filename), LOG_INFO);

    // Simple header
    log_info("Starting OpenOMF v%s, HD remaster build %s", get_version_string(), get_hd_edition_string());
    if(strlen(git_sha1_hash) > 0) {
        log_info("Git SHA1 hash: %s", git_sha1_hash);
    }

    // Random seed. Tests pass --seed so that runs are reproducible.
    rand_seed(init_flags.has_seed ? init_flags.seed : (uint32_t)time(NULL));

    // Init config
    const path settings_filename = get_config_filename();
    const bool first_run = !path_is_file(&settings_filename);
    if(settings_init(path_c(&settings_filename))) {
        err_msgbox("Failed to initialize settings file");
        log_error("Failed to initialize settings file");
        retval = 1;
        goto exit_1;
    }
    settings_load();

    // A player's first start: the HD renderer and a window that fits the desktop. Not when the run names its
    // renderer (every test does), and not for a window size given on the command line.
    if(first_run && strlen(init_flags.force_renderer) == 0) {
        int usable_w = 0, usable_h = 0;
        if(init_flags.window_w <= 0) {
            video_usable_display_size(&usable_w, &usable_h);
        }
        first_run_apply(settings_get(), usable_w, usable_h);
        settings_save();
        log_info("First start: renderer %s, window %dx%d", settings_get()->video.renderer,
                 settings_get()->video.screen_w, settings_get()->video.screen_h);
    }

    // Network game override stuff
    if(ip) {
        log_debug("Connect IP overridden to %s", ip);
        omf_free(settings_get()->net.net_connect_ip);
        settings_get()->net.net_connect_ip = ip;
        // Set ip to NULL here since it will be freed by the settings.
        ip = NULL;
    }
    if(lobbyaddr) {
        log_debug("Lobby address overridden to %s", lobbyaddr);
        oldlobbyaddr = settings_get()->net.net_lobby_address;
        settings_get()->net.net_lobby_address = lobbyaddr;
    }

    if(trace_file) {
        omf_free(settings_get()->net.trace_file);
        settings_get()->net.trace_file = trace_file;
        trace_file = NULL;
    }
    if(connect_port > 0 && connect_port < 0xFFFF) {
        log_debug("Connect Port overridden to %u", connect_port & 0xFFFF);
        settings_get()->net.net_connect_port = connect_port;
    }
    if(listen_port > 0 && listen_port < 0xFFFF) {
        log_debug("Listen Port overridden to %u", listen_port & 0xFFFF);
        settings_get()->net.net_listen_port_start = listen_port;
    }

    if(!time_init()) {
        retval = 1;
        goto exit_2;
    }

    if(!joystick_init()) {
        retval = 1;
        goto exit_3;
    }

    // Init enet
    if(enet_initialize() != 0) {
        err_msgbox("Failed to initialize enet");
        retval = 1;
        goto exit_4;
    }

    // Initialize engine
    if(engine_init(&init_flags)) {
        err_msgbox("Failed to initialize game engine: %s", log_last_error());
        retval = 1;
        goto exit_5;
    }

    // Run
    engine_run(&init_flags);
    retval = 0;

    // Close everything
    engine_close();
exit_5:
    enet_deinitialize();
exit_4:
    joystick_close();
exit_3:
    time_close();
exit_2:
    if(oldlobbyaddr) {
        // we probably don't want to save this override
        settings_get()->net.net_lobby_address = oldlobbyaddr;
    }
    settings_save();
    settings_free();
exit_1:
    log_info("Exit.");
    log_close();
exit_0:
    omf_free(init_flags.rec_files);
    if(init_flags.rec_file_descriptions) {
        for(unsigned i = 0; i < init_flags.playback; i++) {
            str_free(&init_flags.rec_file_descriptions[i]);
        }
        omf_free(init_flags.rec_file_descriptions);
    }
    omf_free(ip);
    omf_free(lobbyaddr);
    omf_free(trace_file);
#if defined(USE_ARGTABLE)
    arg_freetable(argtable, N_ELEMENTS(argtable));
#endif
    return retval;
}
