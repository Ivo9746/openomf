# 17 — Phase 7 results: particles, hit sparks, explosions, screen shake v2

Branch `hd/phase7-effects`, based on the Phase 6 branch (`72eaddf7`). Built and tested on Windows 11 with MSVC 14.44
(Debug and Release) and Mesa 26.3.1 llvmpipe for the screenshot tests.

**No gameplay change.** Effects read presentation events and draw on top of the finished image; nothing they do is
read by the simulation, and they use no random numbers of the game. The state traces and presentation goldens of
Phase 0–6 are unchanged. The classic OpenGL3 renderer is unchanged: particles and screen shake v2 are features of
OpenGL3-HD.

## Exit gate

| Requirement (doc 09) | Result |
|---|---|
| Rollback test (forced rewind and replay) shows no duplicated or missing effects | New test `rollback.<REC>` for each of the 69 RECs that should pass: every 7 ticks of a fight the game goes back 7 ticks and runs them again out of sight, as netplay does after a late input. The effects trace must list each presentation event of the REC's golden exactly once, and no effect may be cancelled. All 69 pass in Debug and in Release: 3,866 rollbacks, 27,062 ticks run a second time, each effect shown once. See [Rollback test](#rollback-test). |
| Hashes unchanged | In the same tests every state that was run again must equal the state it replaces (full state hash, global random generator, object id counter, tick), and the game then goes on with the state that was run again, so the REC's golden state trace and presentation events check every tick after it too. 0 mismatches. `ctest -E soak`: 275 of 275 tests pass in Debug and in Release: the 201 of Phase 6, unchanged, plus 69 `rollback` and 5 `shot-fx` tests. |

## What changed

| Item | Where | Notes |
|---|---|---|
| Presentation events | `presentation_events.[ch]`, `har.c`, `net_controller.c`, `rec_controller.c` | Events of ticks that netplay runs again are no longer dropped: they carry `replayed`. A new `PRESENTATION_EVENT_REWIND` (`presentation_events_rewind(tick)`) marks that the simulation went back in time: written by the netplay replay and by stepping back through a REC. Events also carry the HAR's facing. The presentation trace skips replayed events and rewinds, so its format and goldens are unchanged. |
| Effects | `game/presentation/effects.[ch]` | New. Bursts from events, the rollback ledger and the emitter table. See [How effects work](#how-effects-work). |
| Screen shake v2 | `game/presentation/screen_shake.[ch]` | New. See [Screen shake v2](#screen-shake-v2). The snapshot carries the shake counters (`shake_h`, `shake_v`) besides the classic offsets. |
| Snapshot | `render_snapshot.[ch]`, `game_state.c` | `snap_object.debris`: classic sparks, burning oil and scrap (objects on `LAYER_SCRAP`), which particles can replace. |
| Renderer interface | `renderer.h`, `video.[ch]`, `video/video_particle.h` | Two optional members: `move_target_smooth` (screen offset with fractions of a unit) and `draw_particles`. `video_particle` is the particle as renderers see it; the video layer does not include game headers. |
| OpenGL3-HD | `gl3_hd_renderer.c`, `shaders/hd_particle.{vert,frag}`, `shaders/hd_post.frag` | Particle pass: instanced quads into a half-float particle layer at the HD layer's size, clipped to the playfield. The last pass puts it over the image (premultiplied: light adds, smoke covers). With no particles in a frame the pass is skipped and the last pass gives exactly the Phase 6 pixel. |
| Engine | `engine.c` | Reads events into the effects after every tick, draws particles and the shake each frame at the display time, hides debris with "replace", and the rollback test (`--rollback-test`). |
| Settings and menu | `settings.[ch]`, `hd_pack.[ch]`, `menu_video.c` | Configuration → HD OPTIONS → **PARTICLES** OFF / ON / REPLACE (default **ON**) and **SCREEN SHAKE** CLASSIC / SMOOTH / REDUCED / OFF (default **SMOOTH**). `[video] particles`, `[video] screen_shake`. |
| Command line | `main.c`, `engine.[ch]` | `--particles=off|on|replace`, `--shake=classic|smooth|reduced|off` (over the settings), `--effects-trace <file>` and `--rollback-test <ticks>` (tests). |
| Test hooks | `object.[ch]`, `rec_controller.[ch]` | `object_get_next_id`/`object_set_next_id` and `rec_controller_get_last_tick`/`rec_controller_set_last_tick`, used only by the rollback test. |
| Tests | `testing/test_effects.c`, `RecTests.cmake`, `RunRecTest.cmake`, `RunScreenshotTest.cmake`, `RunSceneTour.cmake` | See [Tests](#tests). |

**"ON" adds, it does not take away.** The default draws particles over the original sparks and scrap, which stay as
they are. "REPLACE" hides the originals (objects on `LAYER_SCRAP`: burning oil, scrap metal, bolts, screws, the
blocking scrape and the scrap that rains in a destruction). Those objects are still simulated; only their drawing is
skipped.

## How effects work

**Bursts, not particles.** An event with an effect starts a *burst*, which stores only the event: tick, type, place,
facing, and a seed made from its key. Every particle is a closed-form function of that seed and the time since the
event (constant gravity, exponential drag, a stop at the arena floor for debris). There is no per-frame particle state
and no particle pool to update:

- the same burst at the same time looks the same at any frame rate, in a screenshot test as in the game;
- a burst that starts late (an event that only happened after a rollback) is drawn as far along as it would have been;
- the random numbers are an integer hash of the seed, so effects never touch `gs->rand`, `rand_*()` or each other.

The display time is the tick before the latest one plus the interpolation alpha, the same time at which Phase 6 draws
the objects. In a hit pause the tick stands still, and so do the particles.

**Emitters** (`effects.c`, one table): each event type has up to five layers of particles (glow, streak, smoke, chunk),
each with a count range, speed, direction and spread, gravity, drag, life, size and colour over life. Angles are
relative to the HAR that was hit: sparks fly behind it, away from the other HAR.

| Event | Effect |
|---|---|
| hit | white flash, 14–20 sparks, embers |
| hit-projectile | orange flash, sparks, a little smoke |
| hit-hazard | blue-white flash and electric sparks all around |
| block, block-projectile | small blue flash and sparks |
| wall | debris and dust (at most every 8 ticks per HAR: the event comes every tick while a HAR is held against the wall) |
| land | dust at the feet (at most every 4 ticks) |
| scrap | flash, metal chunks, sparks |
| defeat | explosion: flash, fire, smoke, sparks, debris |
| destruction | a larger explosion |
| stun | none |

Limits: 128 bursts (the oldest is replaced), 4096 particles per frame (the rest are counted and not drawn). The look is
a programmer's placeholder: the table is meant to be tuned by the artists.

## Rollback

Doc 08 rule 4 says presentation objects are not cloned for rollback. Instead the effects keep a **ledger of keys**:
an event's key is its tick, type and player, and its number among events with the same three in that tick.

1. After a `REWIND` to tick R, the keys of ticks R and later become *pending*.
2. An event that comes again with a pending key confirms it. Its burst goes on as it was: **no duplicate**.
3. An event with a key that is not in the ledger starts its burst *late*: **nothing missing**.
4. A key that is still pending once the simulation is past its tick did not happen after all: its burst is removed.
5. Keys are kept for 600 ticks, longer than any rollback; a scene change or a new game state clears the ledger.

This covers netplay (rollback and replay out of sight, events marked `replayed`) and stepping back through a REC in
the debugger (the game runs the ticks again on screen). The same idea as `sound_tracker_merge()` for sounds.

## Rollback test

`--rollback-test=<N>` (REC playback only): in a fight, every N ticks the engine clones the game state; N ticks later
it writes a `REWIND`, runs the ticks from the clone again with `offscreen` set (as netplay does), compares the result
with the state it replaces, and goes on with the state that was run again. At the end it logs
`Rollback test: <n> rollbacks, <t> ticks run again, <m> mismatches`.

The first version found mismatches in 2 of the first 3 RECs. None were in the simulation; the test was not giving the
ticks the same inputs:

- **The REC controller reads each tick once** (`last_tick`) and **debounces directions with `repeat_tick`, which counts
  down in static ticks.** Static ticks run at 10 ms whatever the game speed, and a rollback does not run them again.
  The controllers are not part of the game state either. The test therefore records the controllers' state
  (`current`, `last`, `repeat`, `repeat_tick`, `queued`, and the REC controller's `last_tick`) before each dynamic
  tick, and sets it again before the same tick runs again: the same inputs, as netplay replays its input transcript.
- **The global random generator and the object id counter** are not part of the game state. The test saves and
  restores them with the clone.

With that, all 69 RECs run every tick of their fights twice with identical results.

**Finding for netplay (not changed, upstream):** netplay's rollback (`net_controller.c`) restores neither the global
random generator nor the object id counter. In a fight `rand_int()` is used for scrap (`har.c`, `arena.c`), so a
rollback across a scrap spawn gives that scrap other velocities than the first time, and every object created after a
rollback gets other ids than it would have. `arena_state_hash` covers only the two HARs, so the peers would not notice.
As far as I can see this changes only how scrap flies (scrap is only on `LAYER_SCRAP`, which no HAR shares), but a state after a rollback is not
bit-identical to the first run. Worth a look before netplay is relied on.

`RunRecTest.cmake` has a new optional parameter `ROLLBACK=<N>`. With it the run must still match the REC's goldens, the
summary must show at least one rollback and 0 mismatches, and the effects trace (`--effects-trace`: each new key in
the format of the presentation trace's event lines, and each cancelled one) must equal the event lines of the
presentation golden.

## Screen shake v2

The simulation counts a shake down once per tick and the original moves the screen by `sin(n) * 5 * n / 15` whole
units (n the counter). Screen shake v2 keeps that curve, but:

- **SMOOTH** follows the counter between two ticks (the interpolation alpha) and keeps the fraction of a unit; the
  screen moves in whole output pixels instead of whole 320x200 units. A shake that starts in the latest tick counts
  down from one more than its first value.
- **REDUCED** is SMOOTH at half the strength, **OFF** keeps the screen still (both for players who get motion sick).
- **CLASSIC** is the original.

It is computed from the snapshot's counters, so it always returns to rest, and it freezes with the hit pause, like
the original. Gamepad rumble is unchanged.

## Tests

- **Unit tests** (`testing/test_effects.c`, 12 tests): a hit starts a burst that is drawn only during its life;
  particles are a function of the time (any order of frames, any run); sparks fly away from the other HAR; after a
  rollback: no duplicate, undone events end, new events start late exactly as far along as without the rollback; two
  events in one tick; scene change and new game state; repeating wall events; the particle limit; the game's random
  generator is untouched; screen shake v2 (classic equals the snapshot, smooth follows the curve between ticks, reduced,
  off, a new shake, no previous tick). 333 unit tests in all (321 before).
- **`rollback.<REC>`** (label `rollback`, 69 tests): see [Rollback test](#rollback-test).
- **`shot-fx.<NAME>`** (labels `shot` and `fx`, 5 tests, only with Mesa): Original+ with particles and smooth shake,
  each capture halfway between two ticks, 1–5 ticks after hits (AIR-HIT), blocks (BLOCK_DIR), wall slams and screen
  shake (POWERPLANT-WALL-SPLAT), a projectile hit (NOVA-GRENADE), and hit, defeat, landing, scrap and destruction with
  "replace" (PYROS_DESTRUCT), against `rectests/screenshots-fx/`. The trace must be unchanged.
- **Every other screenshot test** runs with `--particles=off --shake=classic`: `RunScreenshotTest.cmake` adds them
  unless the test sets them, and `RunSceneTour.cmake` always. Their goldens are unchanged.

## Known gaps and decisions for later phases

- **Particles are drawn over everything.** They have no depth among the game's layers: smoke cannot pass behind a HAR.
  Phase 8 (lighting) is the place to give the particle layer a depth or a second pass behind the HARs.
- **Effects that are part of the move animations** (Pyros' flames, projectiles, the HARs' own hit sprites) are not
  replaced; only the objects on `LAYER_SCRAP` are. An event per projectile spawn and destroy (doc 08 §2) would allow
  more.
- **Particles are clipped to the playfield** in widescreen, like the game objects.
- **Lights** from events (doc 08 layer 4) are Phase 8.
- **Netplay** has not been played with effects. The ledger handles `replayed` events and rewinds, as the rollback test
  shows for REC replays; see the finding above about the global random generator and object ids.
- **Look.** The emitters are placeholders for the artists. They run on the CPU (a closed-form position per particle per
  frame) and are drawn in one instanced call.

## How to run

```
openomf --force-renderer=OpenGL3-HD --play rectests/PYROS_DESTRUCT.REC
openomf --force-renderer=OpenGL3-HD --particles=replace --shake=reduced
openomf --force-renderer=NULL --warp --rollback-test=7 --effects-trace effects.trace --play rectests/AIR-HIT.REC
ctest -C Release -L "rollback|fx" --output-on-failure
```
