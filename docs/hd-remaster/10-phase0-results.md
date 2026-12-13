# 10 — Phase 0 results: baseline and safety net

Branch `hd/phase0-test-baseline`, based on upstream `omf2097/openomf` commit
`66a5310326bd6f19d624d3bc43e44cb50e72fcbd` (2026-12-09).
Built and tested on Windows 11 with MSVC 14.44 (VS Build Tools 2022 17.14), Ninja Multi-Config and
vcpkg (`x64-windows-static`, ports at `db20020a`).

**No gameplay or visual change.** Every change is either test-only (inactive unless a new command-line
option is given), build configuration, or a Windows-only fix in tools and test helpers. One assertion
(Debug builds only) was relaxed, see fix 5 below.

## What was added

| Item | Where | Notes |
|---|---|---|
| `--seed <n>` | `main.c`, `game_state.c` | Seeds the global RNG and the game-state RNG. Without it, both are seeded from the clock as before. |
| `--state-trace <file>` | `game/utils/state_trace.[ch]` | One line per simulated arena tick: `tick int_tick arena_state_hash full_hash`. `full_hash` covers every object (position, velocity, direction, animation, sprite, group/layer, halt), HAR health/endurance/state/move, both RNG states, hit pause and screen shake. Rollback re-simulation (`replay`) is not traced. |
| `--demo-soak <n>` | `main.c`, `game_state.c`, `arena.c` | Plays `n` AI-vs-AI demo matches through the same path as the main menu's DEMO, then exits. Each VS screen and arena reseeds the RNGs from `seed` and the match number. |
| `--demo-soak-har <id>` | `main.c`, `game_state.c` | With `--demo-soak`: player 1 always uses this HAR, player 2 cycles through all 11. Pilots and arena stay random (seeded). |
| CTest REC runner | `cmake-scripts/RecTests.cmake`, `RunRecTest.cmake` | `rec.<NAME>` per REC (70, including the expected-fail `SHOULDFAIL`). Descriptions come from `run_rectests.sh`. Isolated state/config folders per test. |
| Golden traces | `rectests/traces/*.trace` | 69 REC traces, `soak-demo-5.trace` and 11 `soak-<har>.trace` files. Regenerate with `OMF_UPDATE_GOLDENS=1`. |
| Soak test | `cmake-scripts/RunSoakTest.cmake` | `soak.demo`: 5 seeded matches, run twice; traces must be identical to each other and to the golden. `soak.<har>` (11 tests): that HAR as player 1 against every HAR, so all 121 pairings from both sides, over all 5 arenas. Both runs are compared on every tick; the golden keeps every 50th tick plus an MD5 over all ticks of each match (about 150 KB instead of 7 MB). |
| `--screenshot-at <tick>` (repeatable), `--screenshot-dir <dir>` | `main.c`, `engine.c` | Draws and saves the frame right after the given arena tick (`rec<n>-tick<NNNNN>.png`), so the image depends on the simulation only, not on how frames and ticks interleave in wall-clock time. |
| Golden screenshots | `cmake-scripts/RunScreenshotTest.cmake`, `rectests/screenshots/` | `shot.<NAME>`: 12 RECs × 4 frames (48 PNGs, 3.6 MB) through the OpenGL3 renderer on Mesa llvmpipe. Covers all four arenas that have RECs (Stadium, Power Plant, Fire Pit, Desert), hazards, Kreissack and every HAR that appears in a REC (no REC uses Thorn or Shredder). The test also checks that the GL run's state trace matches the NULL-renderer golden. |
| `imgdiff` tool | `tools/imgdiff/main.c` | Compares decoded pixels (not file bytes), prints count/region/max delta and writes a red-on-dark diff image. |
| Trace diff helper | `cmake-scripts/TraceDiff.cmake` | Reports the first differing trace line and the REC/match it belongs to, in linear time. |
| Crash reporting in tests | `main.c` | With `--state-trace` on MSVC, a failed assertion prints to stderr and exits. Before, a dialog box waited for a click until the test timed out. |
| Controller isolation | `cmake-scripts/NoControllers.cmake` | The test scripts turn off SDL's controller backends through environment variables, so a gamepad plugged into the test machine cannot influence a test. The game itself is unchanged. |
| CI workflow | `.github/workflows/hd-regression.yml` | "HD regression": the complete suite on Linux (GCC) and Windows (MSVC), Debug and Release, on every push to an `hd/` branch. Upstream's own workflows are unchanged. |
| Docs | `BUILD.md` "Running the tests" | |

## Upstream problems fixed along the way

1. **Tools did not compile with MSVC** (`/W4 /WX`, C4456 shadowed locals in `chrtool` and `trntool`). Upstream's
   Windows CI builds only the `openomf` target, so this went unnoticed.
2. **Unit tests could not link in Release on any platform.** `test_sound_tracker` needs the NULL audio backend
   and NULL sound sources, which were compiled into Debug only. Test-enabled builds (`USE_TESTS=ON`) now include the
   NULL backends in every configuration; builds without tests are unchanged.
3. **Debug libraries linked into Release.** With vcpkg and a multi-config generator, the plain `find_library`
   lookups for epoxy and CUnit returned `debug/lib` for every configuration (mixing C runtimes, warning LNK4098).
   They now pick the matching build per configuration.
4. **`path_create_tmpdir` failed on the second test run on Windows.** Its name came from the C runtime's
   unseeded `rand()`, so every process produced the same names, and the directories from earlier runs remained.
   It now includes the process id and retries on collisions.
5. **Debug builds crashed when Katana won certain matches** (found by `soak.katana`). `har_finished()` asserted that
   the HAR has a new state, but once a HAR is out of health `har_act()` ignores input, and the winner stays in
   `STATE_NONE` until the arena puts it in `STATE_VICTORY`. The assertion made an exception for a loser already in
   `STATE_DEFEAT`, not for one still falling. It happened in 3 of the 121 pairings (Katana against Thorn, Pyros and
   Shredder). Only the assertion was changed, and Release builds do not contain it, so gameplay is the same.

## Results

| Suite | Debug | Release |
|---|---|---|
| Unit tests (CUnit, 294 tests / 7700 asserts) | pass | pass |
| REC replays, assertions (70) | pass | pass |
| REC replays, golden traces (69) | match | match (same goldens as Debug) |
| `soak.demo` (5 matches, two runs + golden) | pass | pass |
| `soak.<har>` (121 matches, about 271,000 ticks, two runs + golden) | pass | pass (same goldens) |
| Golden screenshots (12 RECs, 48 images, Mesa 26.3.1 llvmpipe) | match | match (same goldens) |

- **Run-to-run determinism:** the REC traces were byte-identical across 7 runs at `ctest -j 1` to `-j 48`.
- **Stability under load:** the complete suite (95 tests) passed 5x in Release at `-j 24` and 2x in Debug at `-j 16`,
  with controllers turned off in the tests. Just before that change, one of 190 Release test runs crashed at startup
  (see "Open issue"). The screenshot tests alone passed another 10x per configuration at `-j 12`.
- **Optimizer independence:** Release traces match the Debug goldens exactly.
- **Sensitivity (mutation test):** nudging HAR x-position by 1/256 px per tick was caught by REC assertions in
  only 3 of 69 recordings; the golden traces caught all 69, each at its first tick.

### CI

All 95 tests first ran green on both systems on 2026-12-13, on GitHub-hosted runners in the fork `Ivo9746/openomf`:
[run 49048826267](https://github.com/Ivo9746/openomf/actions/runs/49048826267), commit `900ba72e`.

| Tests passed | Debug | Release |
|---|---|---|
| Windows (MSVC, Mesa 26.3.1 llvmpipe) | 95 of 95 | 95 of 95 |
| Linux (Ubuntu 26.04, GCC 15.2, Mesa 26.2.4 llvmpipe under Xvfb) | 95 of 95 | 95 of 95 |

- **Platform independence:** Linux matches the goldens that were recorded on Windows, both the simulation traces and
  all 48 screenshots, although compiler, C library and Mesa version differ.
- **Exit gate:** green on Windows and Linux CI with the goldens committed, so it is met.

## Determinism findings

These are the timing dependencies the traces exposed. They are why the trace stops where it does.

1. **Scene switches happen on the wall-clock static tick.** After the arena requests a scene change
   (`game_state_set_next`), dynamic ticks keep running until the next static tick switches scenes. How many run
   depends on timing. Traces therefore stop at the request, and for RECs at the last recorded input.
2. **`arena_end()` runs repeatedly (upstream bug, not fixed: gameplay change).** The end-of-match block is in
   `arena_dynamic_tick`, so `arena_end()` executes on every dynamic tick between the request and the switch.
   Each call repeats `wins++`/`losses++`, tournament money and rank changes, and `rand_int()` for Plug's
   comments. At normal speed this is usually one call; with `--warp` or frame hitches it can be several.
   Proposed fix for a later phase (needs approval): run the end-of-match bookkeeping once, guarded by a flag.
3. **The game-state RNG was seeded from the clock** even when the global RNG was not. RECs reseed it, but demo
   and other modes did not; `--seed` now covers both.
4. **`int_tick` counts menu-screen ticks.** Outside the arena, input is ignored for the first 25 static ticks
   (250 ms of wall-clock time, `scene_input_poll`), so the number of dynamic ticks spent on the VS screen depends
   on CPU load. `gs->int_tick` keeps counting through it, so under heavy load (Mesa tests running alongside) the
   soak trace's `int_tick` column drifted by a few ticks while both state hashes stayed identical. Only netplay
   reads `int_tick`. The trace now prints it relative to the arena's first tick.
5. **The OpenGL3 shadow shader reads outside the sprite (upstream bug, not fixed: visual change).** HAR shadows are
   drawn at a quarter of the sprite height, and `palette.frag` takes four samples per pixel at texture rows
   -1, 0, +1 and +2. When the sprite height is an exact multiple of 4, the last sample of the bottom shadow row
   lands one row below the sprite, in the texture atlas. There it finds a neighbouring sprite or leftovers from
   earlier frames: `atlas_reset()` forgets the entries but does not wipe the texture. In normal play this can
   show as a few wrong pixels in the bottom row of a shadow. In the screenshot tests it caused random 4-34 pixel
   differences. Test captures now start from a wiped atlas (`video_clear_sprite_cache()`, called only for
   `--screenshot-at`). Proposed fix for the renderer phase (needs approval): clamp the samples to the sprite.

## Open issue: rare crash at startup (cause unknown)

Very rarely the game stops at startup on Windows with heap corruption (`0xC0000374`). Seen once in the test suite
(Release) and twice in about 3500 starts of a temporary probe build, all within ten minutes. A later run of about
9700 starts had none, so it depends on something that was not identified.

- What is known: in the probe all heaps were valid right before `joystick_init()`, and the one crash that left a
  message happened inside it, before any game code ran. That function starts SDL 2.32.10's controller support,
  which loads DirectInput, XInput and Windows.Gaming.Input. A BETOP gamepad was connected.
- What is not known: whether the fault is in SDL, Windows, a controller driver, Norton's `aswhook.dll` (loaded into
  every process) or OpenOMF. No stack trace was captured.
- The tests no longer open controllers, so they also no longer exercise this path. **Players with a controller could
  still hit the crash.** Next step: capture a crash dump, or run an AddressSanitizer build.

## Known gaps

- **Golden screenshots** cover arenas only: no menus, VS screen or newsroom, not the fifth arena (no REC uses it),
  and not Thorn or Shredder.
