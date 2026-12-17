#ifndef ENGINE_H
#define ENGINE_H

#include "utils/path.h"
#include "utils/str.h"
#include <stdbool.h>
#include <stdint.h>

// static tick duration, in ms
#define STATIC_TICKS 10

// maximum number of --screenshot-at ticks
#define MAX_TEST_SCREENSHOTS 16

typedef struct engine_init_flags {
    unsigned int net_mode;
    unsigned int record;
    unsigned int playback;
    char force_renderer[16];
    char force_audio_backend[16];
    path *rec_files;
    str *rec_file_descriptions;
    int warpspeed;
    int speed;
    bool exit_rec_on_assert_fail;
    bool has_seed;             // --seed given: seed the random number generators deterministically (tests)
    uint32_t seed;             // value for --seed
    path state_trace;          // --state-trace: write per-tick simulation hashes here (tests)
    path presentation_trace;   // --presentation-trace: write presentation events here (tests)
    unsigned int demo_matches; // --demo-soak: play this many AI-vs-AI demo matches, then exit (tests)
    bool has_demo_har;         // --demo-soak-har given: fixed player 1 HAR, player 2 cycles through all HARs (tests)
    int demo_har;              // value for --demo-soak-har
    uint32_t screenshot_ticks[MAX_TEST_SCREENSHOTS]; // --screenshot-at: arena ticks to capture (tests)
    int screenshot_count;                            // number of --screenshot-at ticks
    path screenshot_dir;                             // --screenshot-dir: where captured PNGs go
    int scene_tour_ticks;                            // --scene-tour: show every scene this many static ticks (tests)
    bool benchmark;                                  // --benchmark: print frame time statistics at exit
    path hd_pack;                                    // --hd-pack: compiled HD pack folder (OpenGL3-HD)
    int hd_render_height;                            // --hd-render-height: HD layer height, 0 = viewport (OpenGL3-HD)
    bool widescreen;                                 // --widescreen: widescreen arenas (OpenGL3-HD), over the setting
    int window_w;                                    // --window: window size over the setting, 0 = setting (tests)
    int window_h;
    bool no_interpolation;  // --no-interpolation: draw the latest tick only (OpenGL3-HD), over the setting
    float screenshot_alpha; // --screenshot-alpha: test captures drawn this far between two ticks, 1 = latest tick
    int fps_limit;          // --fps-limit: frame rate limit over the setting, -1 = setting
    int particles;          // --particles: hd_particles over the setting, -1 = setting
    int screen_shake;       // --shake: screen_shake_mode over the setting, -1 = setting
    int lighting;           // --lighting: 0 off, 1 on over the setting, -1 = setting
    int shadows;            // --shadows: hd_shadows over the setting, -1 = setting
    int bloom;              // --bloom: hd_bloom over the setting, -1 = setting
    int parallax;           // --parallax: 0 off, 1 on over the setting, -1 = setting
    int ambient;            // --ambient: hd_ambient over the setting, -1 = setting
    bool hazard_check;      // --hazard-check: check that hazard hits happen where a hazard is drawn (tests)
    int hud;                // --hud: 0 classic, 1 HD over the setting, -1 = setting
    bool hud_check;         // --hud-check: check every tick that the HD HUD shows the game state (tests)
    path effects_trace;     // --effects-trace: log of the effects started and cancelled (tests)
    int rollback_test;      // --rollback-test: every this many ticks, go back as many and run them again (tests)
    char viewer[128];       // --viewer: run the HD art viewer instead of the game (art_viewer.h)
    path viewer_art;        // --viewer-art: source HD pack for the viewer's checks
    path viewer_shot;       // --viewer-shot: the viewer saves one screenshot here and exits (tests)
} engine_init_flags;

int engine_init(const engine_init_flags *init_flags); // Init window, audiodevice, etc.
void engine_run(const engine_init_flags *init_flags); // Run game
void engine_close(void);                              // Kill window, audiodev

#endif // ENGINE_H
