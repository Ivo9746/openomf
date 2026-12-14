# 11 — Phase 1 results: simulation/presentation seam

Branch `hd/phase1-render-snapshot`, based on the Phase 0 branch (`f708760d`).
Built and tested on Windows 11 with MSVC 14.44, as in Phase 0 (doc 10).

**No gameplay or visual change.** The simulation produces the same state traces as before (all Phase 0 goldens
are unchanged), and the classic renderer draws the same pixels (all 48 golden screenshots are unchanged).

## What was added

| Item | Where | Notes |
|---|---|---|
| Render snapshot | `game/presentation/render_snapshot.[ch]` | Everything needed to draw the game objects of one tick: per object its id, layer, sprite, position, corrections, direction/flip, scale, effects, opacity, palette range, shadow; plus tick, scene, shake offset, background and HUD values (health, endurance, score). Fixed capacity (2048 objects, the same limit as the OpenGL3 renderer's quads per frame), so building one never allocates. |
| Snapshot builder | `game_state_build_snapshot()` in `game_state.c` | Reads the game state, never writes it. Keeps the original draw order: the player HARs get their own layers (passive behind, active in front of the middle layer). |
| Double buffer | `render_snapshot_buffer` (static, in `engine.c`) | `advance` after every dynamic tick; the previous snapshot stays available for interpolation by `object_id`. Its surface pointers are cleared, because a scene change frees the surfaces. |
| Classic renderer from the snapshot | `game/presentation/classic_render.[ch]` | The drawing maths and layer order of `object_render()`, `object_render_shadow()` and `game_state_render()`, moved here and fed from snapshot objects. `object_render()` stays as a thin wrapper for scenes that draw single objects. |
| Screen shake through the snapshot | `game_state.c`, `engine.c` | The dynamic tick stores the offset in the game state (`shake_offset_x/y`) instead of calling `video_move_target()`. The snapshot carries it, and the engine applies it right before drawing. The offset carries over when the game state is replaced, as the video target did before. |
| Presentation events | `game/presentation/presentation_events.[ch]`, `har.c` | Ring queue (256 events) fed from `fire_hooks()`: hit, hit by projectile, hazard hit, block, projectile blocked, wall, landing, stun, defeat, scrap, destruction. Hits and blocks carry the point of impact; the others the HAR position. Every reader has its own cursor. Netplay re-simulation (`gs->offscreen`) adds nothing, because those ticks were already shown. |
| Presentation RNG | `presentation_random()` | A generator of its own for visual effects, so they never draw from the simulation's generators. |
| `--presentation-trace <file>` | `game/presentation/presentation_trace.[ch]`, `main.c` | Writes every event (`<tick> <event> p<n> <x> <y>`), every change in HUD values (`<tick> hud h1 h2 s1 s2`) and in the shake offset (`<tick> shake x y`), over the same ticks as the state trace. The last line counts the allocations made while building and drawing snapshots. |
| Allocation counter | `utils/allocator.c`, `allocator_default.h` | Counts every `omf_malloc`, `omf_calloc` and `omf_realloc` per thread. The REC tests count around building the snapshot and drawing its objects; they run the NULL renderer, so memory the OpenGL3 renderer or its driver might allocate is not measured. Compiled in only when tests are enabled (`OMF_COUNT_ALLOCATIONS`); normal builds are unchanged. |
| Golden presentation events | `rectests/presentation/*.events` | One per REC (69). `rec.<NAME>` now also checks that `# allocations 0` is the last line and that the events match the golden. |
| Unit tests | `testing/test_presentation.c` | Event order, independent readers, overflow, event names, presentation RNG leaves the simulation's generators alone, snapshot copy of an object, allocation counter. |

Cleanups needed for the seam: the field `object.cur_surface` was written during drawing and read nowhere except
by one leftover write in `vs.c`; it is removed. `scene_render()` no longer draws the background; the game state
draws it from the snapshot.

### Left out on purpose

- **`palette_fx` in the snapshot** (doc 08): nothing consumes it yet, and the HD renderer can read it from
  `vga_state` when it needs it. Added with the first consumer.
- **Projectile spawn/destroy events:** they are not HAR hooks. A renderer can see them from object ids that appear in
  or disappear from the snapshot.
- **Menus, HUD and other scene graphics** are still drawn directly by their scenes, as the roadmap intends (the HD
  HUD comes in Phase 10).

## Results

| Suite | Debug | Release |
|---|---|---|
| Unit tests (CUnit, 301 tests / 8012 asserts; 7 new) | pass | pass |
| REC replays, assertions (70) | pass | pass |
| REC replays, state traces (69) | identical to the Phase 0 goldens | identical |
| REC replays, presentation events (69, new goldens) | match | match (same goldens) |
| Allocations while building and drawing snapshots (69 RECs) | 0 | 0 |
| `soak.demo` and `soak.<har>` (126 matches) | identical to the Phase 0 goldens | identical |
| Golden screenshots (12 RECs, 48 images, OpenGL3 on llvmpipe) | pixel-identical to the Phase 0 goldens | pixel-identical |

The final code passed the complete suite (95 tests) twice in Release and once in Debug; the code before the shake
lines were added to the trace passed it three times in Release and twice in Debug. None of the Phase 0 goldens
(state traces, soak traces, screenshots) was changed.

### Old and new drawing compared call by call

The goldens see only what the tests capture. To cover every frame, a temporary build (not committed) ran the
old drawing code and the new snapshot path side by side on every frame and compared every draw call they made:
surface, destination rectangle, remap, palette range, opacity, flip and options, plus the shake offset that
reached the renderer. Any difference would have stopped the game.

| Run | Comparisons (whole frames, and single objects that scenes draw themselves) | Draw calls compared | Frames with shake |
|---|---|---|---|
| 5 seeded demo matches (VS screen, arena, all scene changes) | 942,785 | 10,330,093 | 36,591 |
| 11 other screens, each about 9 seconds: OpenOMF logo, intro, main menu, the three endings, credits, mechlab, melee, newsroom, scoreboard | 19,976,140 | 36,550,022 | 0 |

No difference was found. Not covered: the network lobby (needs a server) and the tournament cutscene (could not
be entered outside a tournament, see below).

### Do the tests notice a broken renderer?

Three deliberate faults, each built and run against the REC and screenshot tests:

| Fault | Where | Caught by |
|---|---|---|
| The renderer ignores the shake offset | `engine.c` | `shot.DIVING-CLAW`: 77,454 pixels differ at tick 180. Only 1 of the 48 golden images was taken while the screen shakes, so this check rests on one image (plus the call-by-call comparison above). |
| Shadows drawn one pixel lower | `classic_render.c` | All 12 `shot.*` tests, all 48 images |
| The tick passes on half the shake | `game_state.c` | 15 `rec.*` tests: presentation events differ (`shake` lines). State traces stay identical, as they should: the offset is presentation, not simulation. |

## Found along the way (not changed)

- **After a scene fails to load, the engine still draws one frame and crashes.** `game_state_swap_scene()` frees
  `gs->sc` and sets it to NULL; `engine_run()` then draws before it checks `run` again. The old
  `game_state_render()` read `gs->sc->bk_data` in the same way, so this is not new. It only happens when a scene's
  data is broken or a scene is entered at a wrong time (found by forcing `SCENE_TRN_CUTSCENE` without a tournament).
- **Windows refused to start processes for a few minutes during one test run.** 93 test runs failed with
  "Joystick initialization failed: The message box encountered an error" (SDL could not even show the error box),
  and at the same moment `vcvarsall.bat` failed with 0xC0000142. The controller backends were already off
  (`NoControllers.cmake`). Repeating the same runs passed. Most likely cause, found later: another session on
  the same machine was starting the game 20 times in parallel under a debugger at that moment, and together with
  these 12-16 parallel runs that used up the window resources of the Windows logon session. The tests now run with
  at most 8 in parallel on this machine.
