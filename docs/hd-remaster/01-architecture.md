# 01 — Architecture Overview

## 1. Facts at a glance

| Item | Value |
|---|---|
| Language | C11 (`CMAKE_C_STANDARD 11`), MIT license |
| Size | ~89k lines across 481 `.c/.h` files (including tools, tests and vendored code) |
| Build | CMake ≥ 3.16, vcpkg manifest (`vcpkg.json`), precompiled headers |
| Platform layer | SDL2 (window, input, timing), libepoxy (GL loading), SDL2_mixer (audio) |
| Other deps | enet (netplay), libxmp (PSM tracker music), opusfile, libpng, libconfuse (config), argtable3, miniz/zip (mods), miniupnpc / natpmp (optional) |
| Targets | Windows (MSVC, MinGW), Linux (deb, AppImage, Flatpak resources), macOS arm, PSP |
| Executables | `openomf` plus optional tools (`bktool`, `aftool`, `rectool`, `pcxtool`, … in `tools/`) |

## 2. Module map

| Directory | Responsibility | Notable files |
|---|---|---|
| `src/main.c`, `src/engine.c` | Startup, CLI flags, subsystem init/shutdown, **main loop** | `engine_run()` |
| `src/game/` | Game state, scenes, game objects, GUI | `game_state.c` (1.3k lines) |
| `src/game/protos/` | Base "classes": `object`, `scene`, animation `player`, hit intersection | `object.c`, `player.c`, `intersect.c` |
| `src/game/objects/` | Object kinds: `har` (robot), `projectile`, `scrap`, `hazard` | `har.c` (2.65k lines, core combat) |
| `src/game/scenes/` | One file per scene: intro, menus, mechlab, VS, melee, newsroom, **arena**, lobby, scoreboard, credits, cutscenes | `arena.c` (1.9k lines) |
| `src/game/gui/` | Widget toolkit: menus, text, gauges, progress bars, portraits | `component.c`, `text/` |
| `src/game/audio/` | Rollback-aware sound tracker, music tracker | `sound_tracker.c` |
| `src/game/utils/` | Settings, scores, serial (netplay serialisation), NAT, HAR screencaps | |
| `src/controller/` | Input sources behind one `controller` interface: keyboard, joystick, **AI**, **network (rollback)**, **REC playback**, spectator | `ai_controller.c` (2.6k), `net_controller.c` (1.2k) |
| `src/formats/` | Readers/writers for every original file format (AF, BK, sprites, palettes, PIC, CHR, TRN, REC, PCX, fonts, language, sounds, setup, scores) and the animation **script** parser | `script.c`, `rec.c` |
| `src/resources/` | Runtime resource objects built from formats: `animation`, `sprite`, `af`, `bk`, fonts, languages, pilots; **mod manager**; resource paths | `modmanager.c` (1.5k) |
| `src/video/` | Video API, palette/remap state, surfaces, **renderer plugins** | `video.c`, `vga_state.c`, `renderers/opengl3/` |
| `src/audio/` | Audio API, backend plugins (SDL, null), sound/music sources (DAT, PSM, Opus) | `audio.c` |
| `src/console/` | In-game debug console (scene switching, cheats, debug) | |
| `src/utils/` | Containers, strings, fixed-point, RNG, logging, paths, PNG I/O, sprite packer | `fixedpt.h`, `random.h` |
| `shaders/` | GLSL 330: palette pass, RGBA resolve, scalers (none / bilinear / CRT), atlas debug | |
| `testing/` | CUnit unit tests (26 files) | |
| `rectests/` | 70 REC replay files (69 must pass, `SHOULDFAIL.REC` must fail) | |
| `pytest/` | Menu smoke tests driven through the console | |
| `tools/` | CLI tools for inspecting/converting original assets | |

## 3. Layering (as built)

```
 main.c ──> engine.c (SDL event pump, tick scheduler, render call)
               │
               ▼
          game_state  ── owns ──> scene (one active) ──> scene-specific userdata (arena_local, …)
               │                     │
               │                     └── bk_data (scene BK), af_data[2] (fighter AFs), script_cache
               ├── objects: vector<render_obj{layer, persistent, singleton, object*}>
               │        object ──> userdata: har | projectile | scrap | hazard | (plain BK animation)
               │        object ──> cur_animation ──> sprites[] ──> surface (indexed pixels)
               ├── players[2] ──> pilot, score, controller (keyboard/joystick/AI/net/rec)
               ├── sound_tracker (rollback-aware)
               └── rand (seeded RNG), match_settings, tick counters

 Rendering: game_state_render() ──> scene_render ──> object_render(obj) ──> video_draw_full()
                                                    ──> scene_render_overlay (HUD, menus)
            video.c ──> current renderer plugin (opengl3 | null)
            vga_state (palette + remap tables + per-frame palette transforms) ──> renderer
```

The code is object-oriented C: `object`, `scene`, `controller`, `renderer` and audio backends are structs of function pointers with a `userdata` pointer.

## 4. Core types

| Type | File | Role |
|---|---|---|
| `game_state` | `game/game_state_type.h` | Root of all mutable game state. Cloneable (`game_state_clone`) for rollback. |
| `scene` | `game/protos/scene.h` | Active screen; callbacks for tick, input, render, overlay, palette transform, clone. |
| `object` | `game/protos/object.h` | Anything animated: position/velocity (fixed-point), direction, group/layer masks for collision, animation playback state, video-effect flags, callbacks. |
| `har` | `game/objects/har.h` | Robot state: health, endurance (stun), state machine, input buffer, rehit tracking, hooks. Stored as `object->userdata`. |
| `game_player` | `game/game_player.h` | Pilot data, score, controller, HAR object id. |
| `controller` | `controller/controller.h` | Uniform input/event source (local, AI, network, REC). |
| `animation` / `sprite` / `surface` | `resources/`, `video/surface.h` | Animation string + collision coords + sprites; sprite = offset + indexed surface. |
| `renderer` | `video/renderers/renderer.h` | Plugin interface (setup, draw_surface, prepare/finish, offscreen area capture, screenshot). |

## 5. Startup sequence (`engine_init`)

Video → audio → sound loader (SOUNDS.DAT) → languages → fonts → alternate palettes → console → OSD → mod manager → VGA state. Then `engine_run` creates the `game_state`: either REC playback straight into an arena, the OpenOMF intro, or the menu for netplay.

## 6. Scenes

`SCENE_INTRO, OPENOMF, MENU, END, END1, END2, CREDITS, MECHLAB, VS, MELEE, NEWSROOM, ARENA0–4, TRN_CUTSCENE, SCOREBOARD, LOBBY` (`game/common_defines.h`). Each scene loads one BK file (scene graphics, palettes, animations). The arenas also load two AF files (the fighters). Scene changes go through `game_state_set_next()` with a 30-static-tick palette crossfade.

## 7. Cross-cutting concerns

- **Global singletons:** settings (`settings_get()`), `vga_state`, the current renderer, the audio backend, the mod registry, the global RNG and a static object-id counter (`object.c:16`). These matter for the HD work: the renderer reads `vga_state`, which simulation code mutates through palette transforms.
- **Networking:** enet peer-to-peer with rollback (`net_controller.c`) plus a lobby (`lobby.c`).
- **Config:** libconfuse-backed settings file. Paths are documented in `PATHS.md`.
- **Debug tooling:** console (`` ` `` / Tab), F5 visual debugger (tick stepping), F6 debug overlays, F9/F10 atlas view, F1 screenshot, F2 palette dump, F3 save REC. See `DEBUG-KEYS.md`.

## 8. Implemented vs missing (architecture level)

| Capability | Status |
|---|---|
| Faithful gameplay, all HARs, tournament, mechlab, netplay, AI | **Implemented** (upstream's main focus) |
| Pluggable renderer | **Implemented** (interface + GL3 + null) |
| Integer-scaled internal framebuffer (`fb_scale`) and scaler shaders (none/bilinear/CRT) | **Implemented** |
| Mod system: PNG sprite and background replacement, move data overrides, music | **Implemented**, but palette-quantised and coupled to collision (see doc 06) |
| Explicit simulation/presentation boundary (snapshot) | **Missing** |
| RGBA / true-colour rendering path | **Missing** |
| Widescreen | **Missing** (4:3 letterbox or stretch only) |
| Interpolated presentation | **Missing** |
| Lighting, particles, post-processing, parallax | **Missing** |
| High-resolution HUD | **Missing** (HUD drawn in 320×200 space) |
