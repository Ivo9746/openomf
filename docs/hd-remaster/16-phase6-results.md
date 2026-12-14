# 16 — Phase 6 results: smooth presentation

Branch `hd/phase6-smooth`, based on the Phase 5 branch (`46c235c0`). Built and tested on Windows 11 with MSVC 14.44
(Debug and Release), Mesa 26.3.1 llvmpipe for the screenshot tests, and an NVIDIA RTX 3060 Ti on a 144 Hz monitor
for the measurements.

**No gameplay change.** Interpolation reads two snapshots and draws a third; it never touches the simulation. The
state traces and every golden from Phase 0–5 are unchanged. The classic OpenGL3 renderer is unchanged as well:
interpolation and the new frame pacing are features of OpenGL3-HD.

## Exit gate

| Requirement (doc 09) | Result |
|---|---|
| Frame-time variance targets met | Targets (vsync off, frame rate limit, no texture loading): average within 0.5% of the target, standard deviation at most 0.5 ms, 99th percentile at most 1 ms over the target. Met at 60, 120 and 144 Hz: standard deviation 0.34, 0.14 and 0.12 ms, 99th percentile 0.44, 0.41 and 0.33 ms over the target. See [Frame pacing](#frame-pacing). |
| Input-to-photon latency measured and documented | `--benchmark` now measures the latency from a key press to the presented frame, with and without interpolation. Without it a key press shows on screen after 16–22 ms on average; with it the change starts in the same frame and is complete one tick (about 32 ms) later. The part after the present (scanout, panel) cannot be measured in software; it is estimated. See [Latency](#latency). |
| REC/hash suite unchanged | `ctest -E soak`: 201 of 201 tests pass in Debug and in Release: the 188 of Phase 5 plus 12 `shot-interp` tests and `shot-interp-off`. The unit tests grew from 313 to 321 tests. |

## What changed

| Item | Where | Notes |
|---|---|---|
| Interpolation | `game/presentation/interpolation.[ch]` | New. `render_snapshot_interpolate(previous, current, alpha, out)`: a copy of `current` with each object's position `alpha` of the way from the previous tick. Objects are paired by `object_id` through a hash table built per frame (no allocation). |
| Engine | `engine.c` | Draws the interpolated snapshot when the renderer asks for it and the setting is on. The loop counts wall time with the performance counter (see [Timing](#timing)). `--benchmark` records frame presents, input polls and ticks. |
| Renderer interface | `renderer.h`, `video.[ch]` | Two optional members: `hd_presentation` (true for OpenGL3-HD: the engine may interpolate for it) and `last_present()` (when the last frame was handed to the window system). `video_hd_presentation()` and `video_last_present()`. |
| Frame pacing | `gl3_hd_renderer.c` | Deadline-based frame rate limiter, see [Frame pacing](#frame-pacing). |
| Settings | `settings.[ch]`, `hd_pack.[ch]` | `[video] interpolation` (default **on**). |
| Menu | `menu_video.c` | Configuration → HD OPTIONS → **SMOOTH MOTION** OFF/ON, applied from the next frame. |
| Command line | `main.c`, `engine.[ch]` | `--no-interpolation`, `--fps-limit <0..1000>` (over the setting, for measurements), `--screenshot-alpha <0..1>` (tests). |
| Tests | `testing/test_interpolation.c`, `RecTests.cmake`, `RunScreenshotTest.cmake` | See [Tests](#tests). |

## How interpolation works

A dynamic tick lasts 8 to 68 ms, depending on the game speed: 28 ms at the default speed. The screen refreshes every
7 to 17 ms. Drawing only the latest tick makes everything move in steps of one tick, a few units at a time. Now
each frame is drawn `alpha` of the way between the tick before and the latest tick, where `alpha` is the part of the
current tick that has passed (`dynamic_wait / ms_per_dyntick`, doc 02).

- **Only positions are interpolated.** The sprite frame, effects, palette and everything else come from the latest
  tick, so the frame on screen is always the frame the simulation is on (doc 05 §6). Positions stay in fixed point;
  the renderer draws them in whole units, as before.
- **New objects** have no previous position: they are drawn where they are.
- **Jumps.** An object that moved more than 32 units on either axis in one tick is drawn where it is now, as in the
  original. The limit comes from measuring every REC and 33 AI matches: walking, flying and knockback stay under
  about 30 units per tick. Larger moves are HARs placed at their start for a new round (160–190 units), teleports
  (over 400 units) and throws that carry the victim with the thrower's frames (60–90 units). Drawing those halfway
  would show them where they never were.
- **No interpolation across** a scene change, a rewind or a new match (the tick number goes back), a gap of more than
  one tick, or a first tick. Hit pause repeats a tick number; that is interpolated normally (nothing moves).
- **The HUD and the screen shake** are not interpolated. HUD objects (portraits, round tokens) stay where the game
  puts them. The shake is a deliberate jolt per tick; smoothing it would change how a hit feels. Doc 08 §5 listed
  both as candidates; this is a decision against them.
- **Test captures** (`--screenshot-at`, the scene tour) draw the latest tick, so every existing golden still applies.
  `--screenshot-alpha` draws them between two ticks instead.

The game log ends with a summary, for example: *Interpolation: 1594 frames drawn between two ticks; 44212 objects
moved, 1093 new, 0 jumped more than 32 units; 6 frames drawn as the last tick (scene change, rewind)*.

## Timing

The loop used to count wall time with `time_ms()`, in whole milliseconds, read twice per frame. It now reads the
performance counter once per frame and keeps the part of a millisecond that is left over for the next frame. The tick
scheduler still works in whole milliseconds and its rules are unchanged; it only stops losing the time between the
two reads. The left-over fraction makes `alpha` exact: in whole milliseconds, `alpha` would jump in steps of 1/28 of
a tick, which shows as uneven motion at 120 and 144 Hz.

## Frame pacing

The old limiter (still in the classic renderer) slept with `SDL_Delay` for the rest of the frame, rounded down to a
whole millisecond, measured from the end of the previous wait. Each frame came out a little short or long and the
errors added up: at a 60 Hz limit the classic renderer runs at 59.4 FPS.

OpenGL3-HD now paces on a fixed schedule: frame *n* may start at `start + n × period`. It sleeps in 1 ms steps while
the deadline is more than 2 ms away and waits out the rest in a busy loop. A frame that is late by less than a period
is caught up; a later one starts a new schedule. The wait comes right after the swap, before the next frame polls
input, so it adds no latency. The busy wait costs up to 2 ms of one CPU core per frame.

Measured on PYROS_DESTRUCT at normal speed, 1280×720, vsync off, Original+ (no HD pack), times between presents:

| Limit | FPS | Average | Median | 95% | 99% | Max | Std dev |
|---|---|---|---|---|---|---|---|
| 60 | 60.0 | 16.67 ms | 16.66 ms | 16.93 ms | 17.11 ms | 21.73 ms | 0.344 ms |
| 120 | 120.0 | 8.33 ms | 8.33 ms | 8.57 ms | 8.74 ms | 9.03 ms | 0.141 ms |
| 144 | 144.0 | 6.94 ms | 6.95 ms | 7.12 ms | 7.27 ms | 7.63 ms | 0.119 ms |
| 144, interpolation off | 144.0 | 6.94 ms | 6.94 ms | 7.10 ms | 7.22 ms | 8.01 ms | 0.104 ms |
| vsync on (144 Hz monitor), no limit | 144.0 | 6.94 ms | 6.94 ms | 7.16 ms | 7.27 ms | 7.75 ms | 0.129 ms |
| Classic renderer, old limiter, 60 | 59.4 | 16.84 ms | 16.87 ms | 17.28 ms | 17.62 ms | 18.07 ms | 0.305 ms |
| Classic renderer, old limiter, 144 | 144.0 | 6.94 ms | 7.00 ms | 7.51 ms | 7.62 ms | 8.07 ms | 0.372 ms |

The classic renderer does not report its presents, so its rows are times between finished frames, after the
limiter's sleep. With and without interpolation the frame times are the same within the noise of the measurement.

With the 2× HD pack the same run has one frame of 160 ms: the first use of a texture array (a known gap since Phase 4).
The other frames match the table (median 6.95 ms, 99% 7.29 ms at 144 Hz).

## Latency

`--benchmark` records three things: when the loop polled input (SDL updates the keyboard state there), when each
dynamic tick started (the tick reads the keyboard state), and when each frame was presented and which tick it shows.
At the end it follows a key press made at 100,000 evenly spread moments through that timeline:

- **key to tick:** to the first tick that reads the key;
- **key to first change:** to the first presented frame that contains that tick;
- **key to full change:** to the first presented frame that shows that tick completely. Without interpolation that is
  the same frame. With interpolation the first frame shows the change only `alpha` of the way, growing over the next
  tick; it is complete in the first frame after the following tick.

Measured at 144 Hz, vsync off, default game speed (28 ms ticks), four runs each:

| | Key to first change: average | median | 95% | 99% | Key to full change: average |
|---|---|---|---|---|---|
| Interpolation off | 16.4–21.6 ms | 15.2–20.4 ms | 35–40 ms | 62–67 ms | same as first change |
| Interpolation on | 16.4–22.0 ms | 15.2–20.9 ms | 35–41 ms | 62–67 ms | 48.3–54.0 ms |
| Vsync on, no limit | 23.1 ms | 21.9 ms | 42.0 ms | 68.6 ms | 55.0 ms |

- Most of the latency is the game's own tick: a key waits on average half a tick (14 ms) for the next tick that reads
  it. The long tail (99%: 62 ms) is hit pause and hit slowdown, which make ticks longer.
- Interpolation does not delay the first change, but the change is drawn over one tick: **it adds about one tick
  (28–32 ms at the default speed, 8 ms at the fastest) until the full change is visible.** This is the cost doc 08 §5
  predicted. Players who want the original response can switch SMOOTH MOTION off.
- The spread between runs (16 or 22 ms) is the phase between the frame schedule and the tick schedule, which is set
  by when the game started; it is not caused by interpolation.
- **Not measured:** the OS delivering the key (about 1 ms for USB at 1000 Hz), the GPU finishing the frame after the
  swap, scanout (on average half a refresh, 3.5 ms at 144 Hz) and the panel's response (a few ms). Input-to-photon
  is therefore about 5–10 ms more than the table. Measuring it needs a camera or a light sensor on the screen.

## Tests

- **Unit tests** (`testing/test_interpolation.c`, 8 tests): halfway and both ends (1 gives the current tick byte for
  byte), fractions of a unit, new objects, the jump limit on both sides, HUD objects, no interpolation across scene
  changes, rewinds and gaps (but through hit pause), and a full snapshot of 2048 objects in reverse order.
- **`shot-interp.<NAME>`** (labels `shot` and `interp`, only with Mesa): the 12 shot RECs through OpenGL3-HD without a
  pack, each capture drawn halfway between two ticks (`--screenshot-alpha=0.5`), against
  `rectests/screenshots-interp/`. The trace must be unchanged, and at least one capture per REC must differ from the
  Original image, so that the test cannot pass by drawing the plain frames. Three RECs are exempt from that rule: at
  their captured ticks nothing moves (a frozen HAR, a grab, a win pose). Over the 12 RECs, 15 of the 48 captures
  differ from the Original ones.
- **`shot-interp-off.AIR-HIT`**: the same half-tick captures with `--no-interpolation` must equal the Original images.
- `RunScreenshotTest.cmake` has a new optional parameter `DIFFERENT_FROM` for the rule above.
- Every other screenshot test runs with interpolation on (the default) and still matches its golden: captures draw
  the latest tick.

## Known gaps and decisions for later phases

- **Positions are drawn in whole units.** The classic pass and the HD layer must stay aligned (the composite of
  Phase 4 compares them pixel for pixel), and the classic framebuffer has one pixel per unit at `fb_scale` 1. At 4K one
  unit is 10.8 pixels, so slow motion still moves in visible steps. Sub-unit positions need the classic pass at a higher
  `fb_scale` or an HD layer that no longer depends on it.
- **The `e` tag** (a HAR moved to the enemy's position) is only caught by the 32-unit limit. A short `e` move is drawn
  as a very fast slide over one tick.
- **HUD values and palette fades** are not interpolated (doc 05 §6 allows it). They change slowly enough per tick.
- **Busy wait.** Frame pacing spins for up to 2 ms per frame. A high-resolution waitable timer (Windows) or
  `clock_nanosleep` could replace most of it.
- **The classic renderer keeps its old limiter.** Its 60 Hz limit gives 59.4 FPS. The new pacing could move there too,
  but Brief A leaves the classic renderer unchanged.
- **Netplay** has not been tried with interpolation. A rollback replaces positions between two ticks; interpolation
  then smooths the correction over one tick. Doc 09 R7 suggests turning it off for netplay if that looks wrong.

## How to run

```
openomf --force-renderer=OpenGL3-HD --fps-limit=144
openomf --force-renderer=OpenGL3-HD --fps-limit=144 --benchmark --play rectests/PYROS_DESTRUCT.REC
openomf --force-renderer=OpenGL3-HD --fps-limit=144 --benchmark --no-interpolation --play rectests/PYROS_DESTRUCT.REC
ctest -C Release -L interp --output-on-failure
```
