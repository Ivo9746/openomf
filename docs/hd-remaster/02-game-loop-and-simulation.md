# 02 — Game Loop & Simulation

## 1. Main loop (`src/engine.c`, `engine_run`)

Each iteration:

1. **Pump SDL events.** Debug keys (F1–F10, Backspace rewind in REC playback), window events, console toggle. Other events go to `game_state_handle_event()` → `scene_event()`.
2. **Accumulate time.** `frame_dt = now - frame_start` is added to two accumulators, `static_wait` and `dynamic_wait`. Each is capped at `TICK_EXPIRY_MS = 100`, so after a stall the game drops time instead of spiralling.
3. **Run ticks.** Up to `MAX_TICKS_PER_FRAME = 10` loop passes; each pass may run one static and one dynamic tick:
   - **Static tick** (`game_state_static_tick`), fixed `STATIC_TICKS = 10 ms` (100 Hz): crossfade counters, scene switching, controller polling, `scene_static_tick`, per-object static ticks, console and OSD. Used for menus and other speed-independent things.
   - **Dynamic tick** (`game_state_dynamic_tick`), every `game_state_ms_per_dyntick()` ms: **all gameplay**.
   - After any tick: `game_state_palette_transform()` + `vga_state_render()` recompute the palette.
4. **Render once** with the latest state: `video_render_prepare` → `game_state_render` → debug overlays → OSD → console → `video_render_finish` (present, optional frame limiter).

There is **no interpolation** between ticks. The rendered frame is the state after the last tick.

## 2. Tick rates

`game_state_ms_per_dyntick()` (`game_state.c:1348`), arena scenes only (other scenes use 10 ms):

```
ms = 8 + 60 − (60 · speed / 15)      speed = settings.gameplay.speed + 5   (setting 0…10 → speed 5…15)
```

| Speed setting | `gs->speed` | ms / dynamic tick | Ticks / s |
|---|---|---|---|
| 0 (slowest) | 5 | 48 | 20.8 |
| **5 (default)** | **10** | **28** | **35.7** |
| 10 (fastest) | 15 | 8 | 125 |

Modifiers:

- **Hit pause:** `gs->hit_pause` (match setting, default 4) skips gameplay ticks.
- **Slowdown:** `game_state_slowdown()` temporarily lowers `speed`, used for KO slow-motion.
- **`gs->delay`:** an extra 4 ms sleep per tick.
- **Warp mode:** 1 ms per tick, used by the REC tests.

The original game's speed setting changes the real-time length of a tick, not the amount of simulation per tick. Gameplay per tick is therefore identical at every speed. That makes REC tests deterministic, and it means **presentation smoothing must interpolate over a variable tick length.**

## 3. Order inside a dynamic tick (`game_state.c:1029`)

```
log tick
if hit_pause > 0: hit_pause--, return                ← whole world freezes
decay screen shake; call video_move_target(...)     ← PRESENTATION SIDE EFFECT inside the simulation
controller dyn-ticks (input delay, AI think, net)
scene_dynamic_tick (arena: push_players, HUD bar ticks, round state machine, hazards, "rein" scrap)
scene_input_poll (controller_poll → har_act per input)   [skipped during rollback replay]
if not paused:
    game_state_cleanup            remove finished objects
    call_dynamic_tick_advance     age++, attach-follow, halt countdown, animation script advance (select sprite)
    call_move                     object->move (har_move: velocity, gravity, floor, walls, friction, walking)
    call_collide                  O(n²) over pairs with differing groups or HAR–HAR, matching layer masks
    call_dynamic_tick_apply       object->dynamic_tick (har_tick …), screen-shake requests,
                                  apply frame tags (player_run_apply), stride; sound_tracker_tick
    tick++
free controller events, slowdown countdown, int_tick++
```

The comment at `game_state.c:1093` ("Advance animations first so movement and collision see the current tick's frames") shows that the advance/apply split exists to match original frame timing. **Don't reorder it.**

## 4. Determinism mechanisms already present

| Mechanism | Where |
|---|---|
| 24.8 fixed-point positions and velocities (`fixedpt`, 32-bit, 8 fraction bits) | `utils/fixedpt.h`, used in `object`, `har` |
| Seeded per-match RNG `gs->rand`, included in the state hash | `game_state_type.h`, `arena_state_hash` |
| Fixed tick independent of refresh rate | `engine.c` |
| Inputs as discrete per-tick events through `controller` | `controller/` |
| Full state cloning | `game_state_clone`, `object_clone`, `scene_clone`, `game_player_clone` |
| Rollback netcode: clone, rewind, replay inputs, compare hashes | `net_controller.c:342` `rewind_and_replay` |
| Rollback-aware audio: sounds recorded per tick and merged after replay | `game/audio/sound_tracker.c` |
| `gs->offscreen` flag for look-ahead states (suppresses side effects) | `game_state_type.h` |
| REC recording/playback with in-file assertions (position, velocity, health, stamina, state, animation, distance, direction) | `formats/rec.c`, `formats/rec_assertion.c`, `controller/rec_controller.c`, `game_state.c:103-199` |

### Determinism hazards found (relevant to HD work)

1. **Floats inside the simulation.** Mostly at the edges: screen-shake magnitude, palette fade steps, `x_percent/y_percent` scaling, arena "rein" scrap velocity (`arena.c:1364`), HUD bar fractions. Today they only feed presentation or same-platform paths, but **cross-platform netplay determinism with floats isn't guaranteed.** Leave them alone, but don't add more.
2. **The global RNG `rand_*` is used in the simulation.** Scrap and debris velocity, hazards, AI, plug texts. It isn't part of `game_state`, so it isn't cloned for rollback. New presentation code **must not call `rand_*` or `random_*(&gs->rand)`**; it needs its own RNG.
3. **The static object-id counter** (`object.c:16`) increases forever. Presentation-only objects created through `object_create` would shift ids. **HD effects must not create `object`s.**
4. **Presentation inside the simulation:** `video_move_target()` from the dynamic tick, HUD progress bars ticked in `arena_dynamic_tick`, trail ghost objects from `har_tick`, and palette transforms registered per tick. See doc 08 §2 for the planned extraction.

## 5. Scene transitions & game-state replacement

- `game_state_set_next(id)` starts a 30-tick fade. `game_state_static_tick` performs `game_load_new()` when the fade ends.
- `engine_check_and_replace_game_state()` swaps in a whole new `game_state` (used for chained REC playback and rewinding).
- `video_signal_scene_change()` resets the texture atlas on every scene switch.

## 6. What this means for the remaster

- The **tick ordering, tick rate formula, hit pause and fixed-point math stay as they are**.
- The renderer must be able to work from **two consecutive snapshots** plus an `alpha` = `dynamic_wait / ms_per_dyntick` to interpolate. Snapshots are taken after each dynamic tick, never during rollback replays or `offscreen` states.
- Screen shake should become a **value the simulation produces** (`screen_shake_horizontal/vertical`, already in `game_state`). The renderer reads it and applies it. Today the simulation pushes it into the video module itself.
