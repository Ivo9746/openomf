# 05 — Robot Animation System

## 1. Data model

```
AF file (one per HAR, FIGHTR0–10.AF)        BK file (one per scene)
  header: health, endurance, speeds,          background image, ≤ 8 palettes + remap tables,
          jump/fall speed, sound table         sound table
  moves[≤70] (af_move)                        anims[≤50] (bk_info: chain/hazard data, probability …)
    move string (input, e.g. "K6")
    damage, block stun, throw duration,
    category, pos/AI flags, next_move …
    animation ─────────────┐                    animation ──────┐
                           ▼                                    ▼
                    sd_animation / resources/animation
                      start_pos
                      animation string  ← script language (below)
                      extra strings[≤10] (tournament limb-speed variants etc.)
                      collision coords[≤256] {pos, frame_index}   ← hit points per frame
                      sprites[≤255]
                         sprite: pos (offset from object origin), index,
                                 "missing" flag → shares another sprite's pixels,
                                 RLE-encoded indexed pixels, width/height
```

Formats are in `src/formats/` (`af.c`, `bk.c`, `move.c`, `animation.c`, `sprite.c`). Runtime objects are in `src/resources/` (`af.c`, `bk.c`, `animation.c`, `sprite.c`).

## 2. Animation script language

Every animation is driven by a compact string. For example, the HAR recoil bounce set from code (`har.c:738`) is `l20s4sp13zzN3-zzM100`.

- **Frames:** a sprite letter (`A` = sprite 0, `B` = 1, …) followed by a duration in ticks (`N3` = sprite 13 for 3 ticks).
- **Tags** before a frame modify it. `src/formats/script_tag.h` defines **154 tags**. They cover:
  - movement: `x+ x- y+ y-`, velocities, `cx`/`cy` controllable velocity, gravity off
  - grabs: `e`, `ex`, `ey`, attach
  - facing flips: `r`, `ar`
  - loops: `d` jump-to-tick
  - hit behaviour: `ue`, `uh`, `ur`, `un`, `i`, `bn`, `q` multi-hit, `k` damage multiplier
  - spawning other animations: `m` + `mp` flags
  - sound: `s`, `sp` panning, `l` volume
  - screen shake: `bh`/`bv`-style values in the sprite state
  - visual effects: `b*`, `bp*` palette tricks, blend in/out, trails, glow, translucency
  - misc state: stasis, walk-to, arena-specific behaviour
- Parsing and tick lookup happen in `script.c` and `script_reader.c`. Strings are cached per scene (`script_cache`).

**Many tags change gameplay as well as visuals.** Animation scripts are simulation data, not presentation data.

## 3. Playback (`src/game/protos/player.c`)

Per object, `player_animation_state` holds a `script_reader` (current tick and frame), a phase (`HOLD` → `RUNNING` → `FINISHED`), `repeat`, `reverse`, `looping`, `disable_d`, and `pending_apply`.

| Step | Function | When (doc 02 §3) | Effect |
|---|---|---|---|
| Advance | `player_run_advance` | before move/collide | Move the reader one tick (or seek via `d`), detect the end → `finish` callback / repeat, **select the current sprite** so collision sees this tick's frame |
| Apply | `player_run_apply` | after collide | Apply frame tags on frame entry: position deltas, velocities, enemy-relative placement (`e`), spawns, sounds, sprite state (flip, blend, palette tricks, shake) |
| Stride | `object.c:245` | in apply | `stride > 1` runs extra advance/apply pairs in one tick (fast playback, e.g. air-stop uses 7) |

`object_set_animation` / `har_set_ani` switch animations. `object_set_tick_pos` / `player_jump_to_tick` seek within one. Spawned objects (`from_spawn`) skip the same-tick bootstrap so they first render on T+1, which matches original timing.

## 4. On-screen placement

`object_render()` (`object.c:353`) places a sprite from:

- the object origin `pos` (fixed → int)
- the sprite offset `sprite.pos`
- the per-frame `o_correction`
- `x_percent`/`y_percent` scaling (used for portraits)
- the facing XOR flip mode (`FLIP_HORIZONTAL`/`VERTICAL`)
- a special case for vertical flip during `ANIM_JUMPING`

**The anchor is the object origin (feet/centre point), not the sprite's top-left corner.** HD art must preserve the relationship between that origin and the art.

## 5. Frame identity: the key the HD pipeline needs

A displayed frame is fully identified by:

```
(source file, animation id, sprite index)       e.g. (FIGHTR2.AF, move 12, sprite 4)
```

`missing` sprites reuse another sprite's pixels, and BK files also share sprites through a global sprite table (`resources/animation.c:46-71`). A **content fingerprint** (a hash of width, height and the decoded indexed pixels) therefore gives each distinct image exactly one key, and an HD replacement drawn once covers every reuse. Doc 06 §5 proposes using both keys.

## 6. Smoothness: what can and can't be interpolated

| Element | Can it be smoothed? |
|---|---|
| Object position, shadows, camera/screen shake | **Yes.** Interpolate between the previous and current tick snapshot on the render side only. |
| HUD bar values, fades, palette flashes | **Yes**, presentation only |
| Sprite frame changes | **Not by interpolation.** The frame shown must be the frame the simulation is on, or the visual would contradict the hitbox. Smoother motion needs **artist-authored in-between presentation frames**, keyed to `(frame identity, sub-tick fraction)` and selected by the render-side `alpha`. Optional. |

## 7. Implemented vs missing

| Item | Status |
|---|---|
| Full original animation semantics (154 tags, stride, loops, spawns) | Implemented, tested by RECs |
| Stable frame identity exposed to the renderer | **Missing.** The renderer only sees `surface*` with a runtime `guid` |
| Presentation sub-frames / in-betweens | Missing |
| Per-frame HD anchor metadata | Missing. Mods can override `sprite.pos` via hitcoord PNGs, but that changes gameplay too |
