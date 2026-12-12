# 04 — Physics & Collision

All gameplay values below come from the code (file:line given) and are **regression-protected by the REC tests**. Treat them as read-only for this project.

## 1. Units and space

| Quantity | Representation |
|---|---|
| Position, velocity, gravity | `fixedpt` 24.8 (`FIXEDPT_ONE = 0x100`). Hex literals in code are fixed-point: `0x600` = 6.0 |
| Time | Dynamic ticks (doc 02) |
| Playfield | 320×200 px; `ARENA_LEFT_WALL = 20`, `ARENA_RIGHT_WALL = 300`, `ARENA_FLOOR = 190` (`objects/arena_constraints.h`) |
| Facing | `direction` ∈ {−1, +1}; sprites mirror around the object origin |

## 2. Movement (`har_move`, `har.c:610`)

Per dynamic tick, in this order:

1. Early out when grabbed (`is_grabbed`, set by `e`/`ex`/`ey` animation tags) or in stasis.
2. **Air-stop** juggle behaviour (`air_stop` 9/10): freeze, then rebound with velocity (∓6, −6).
3. **Controllable velocity** `cvel` from `cx`/`cy` tags plus input (diagonals × 0.7) (`object.c:319`).
4. `pos += vel + cvel`.
5. **Scripted walk-to** destinations (used by intros and throws).
6. **Wall contact:** `is_wallhugging` when x ≤ 20 or ≥ 300 (disables the `d` loop tag on `cw` frames).
7. **Floor** (y ≥ 190 unless the `ax` tag is set): clamp to the floor, clear rehits, then resolve landing by state: jump → walk/idle with a 3-tick re-jump delay, recoil → bounce (vel.y > 6 ⇒ vel.y = −3, vel.x /= 2, screen shake; Nova shakes harder), scrap/destruction/victory landings.
   - **Ground friction:** |vel.x| decreases by 1.0 per tick and snaps to 0 below 1.0.
   - **Walking:** `pos.x ± fwd_speed/back_speed` (from the AF file, scaled by pilot agility).
8. **Airborne:** `vel.y += gravity` (or 0xe6 ≈ 0.9 after the KO); **terminal velocity 13.0** (`0xd00`).

Also, every tick: `push_players()` (`arena.c:1179`) separates overlapping HARs, `har_cornerpush()` (`har.c:1288`) applies corner push-back, and `har_check_closeness()` handles proximity.

## 3. Collision broad phase (`game_state_call_collide`, `game_state.c:855`)

An O(n²) loop over all objects. A pair is tested when `a.group != b.group` (or both are HARs, and neither is `GROUP_UNKNOWN`) **and** `a.layers & b.layers`. Groups: HAR, SCRAP, PROJECTILE, HAZARD, ANNOUNCEMENT. Layers: `LAYER_HAR1/2`, `LAYER_SCRAP`, `LAYER_PROJECTILE`, `LAYER_HAZARD` (`har.h:18`). Dispatch goes to `har_collide` → `har_collide_with_har / _projectile / _hazard`.

## 4. Hit detection: the most important constraint (`protos/intersect.c`)

Hitboxes aren't rectangles. Each animation has **collision coordinates** (hit points) per sprite frame (`collision_coord{pos, frame_index}`, loaded from AF/BK). For the attacker's current frame:

1. Each hit point is transformed to world space, taking facing and the `r` tag into account.
2. It's converted into the **target's current sprite** local space.
3. If it lands inside the target sprite's bounds, the **target sprite's indexed pixel** at that position is read: `sfc->data[y*w + x]`.
4. It's a hit if the pixel isn't transparent **and**, for HAR targets, its **palette index is < 96** (robot body colours, not effects).
5. The hit position is the average of the matching points, which is where sparks and scrap spawn.

`intersect_object_object` (AABB from sprite offset + surface size) is used for the coarser checks.

**Consequences for HD:**

- Gameplay depends on the **exact pixel content, dimensions and offsets of the original sprites**.
- Any change to `sprite->data` (surface), `sprite->pos`, or the size returned by `object_get_size()` changes gameplay.
- The existing mod HD path does exactly that (see doc 06 §4).
- **Required design rule:** every gameplay object keeps the *original* indexed surface as its collision surface. HD textures live in a separate presentation-side table keyed by frame identity, and the simulation never sees them.

## 5. HAR-vs-HAR resolution (`har_collide_with_har`, `har.c:1311`)

The rules are applied in this order:

- Skip if the attacker is in stasis, has hit pixels disabled, or the target is down / standing up / wall-damaged / done (unless the `uh` tag is set).
- **Rehit/juggle rules** (match setting `rehit`): no juggling a stunned target, each move rehits only once (`rehits[]`).
- Invincibility per move category (`har_is_invincible`) and throw range (`is_in_range`, match setting `throw_range`).
- A hit lands when the pixel hit succeeds, **or** the move is `CAT_CLOSE` (throw), **or** the `ue` tag hits a grounded target.
- **Blocking** (`har_is_blocking`): block stun, push-back `vel.x = −dir · (block_stun · 0.7407 + 1)` (`0xbe`), and the `i`-tag follow-up.
- **Trades:** if both HARs hit on the same tick the defender's check runs too (`loop` recursion); throws (`CAT_CLOSE`) have priority.
- Air-to-air hits scale the attacker's vel.x by 0.7 (`0xb3`).
- Follow-ups: `move->next_move` chains (throws, multi-part moves) re-check collision on the same tick.

## 6. Damage & stun (`calc_damage_and_stun`, `har.c:848`)

```
base     = move.damage · (k-tag ? (k+10) : 100) / 100   (+1 if multiplier < 100)
Single:   stun = base;                     damage = base · (20 + power) / 30 + 1
Tournament: stun = base · (35 + power) / 45; damage = base · (25 + power) / 35 + 1
            × arm and/or leg power factor ((limb + 3) · 0.192, fixed-point) by move.extra_string_selector
Hazard:   damage = stun = move.damage
Endurance damage applied: (stun · 2 + 12) · 256   (halved for airborne recoil / rehits)
```

Other systems: stun state and recovery (`STUN_RECOVERY_CONSTANT`), endurance regen, `vitality` and `block_damage` match settings, wall slam tolerance (`arena_get_wall_slam_tolerance`, lower in the Power Plant with hazards), destruction/scrap sequences.

## 7. Projectiles & hazards

- **Projectiles** (`objects/projectile.c`) are objects with their own AF move animations, owner id, optional homing/controllable velocity (`cx`/`cy`), and use the same pixel hit test against HARs (`har_collide_with_projectile`, `har.c:1507`).
- **Hazards** (`objects/hazard.c`, `arena_spawn_hazard`) are BK animations with `bk_info` damage data, active per arena when `hazards` is on (fire pit, power plant walls, stadium, etc.).

## 8. Determinism checklist for the remaster

| Must not change | Because |
|---|---|
| Sprite surfaces, offsets and sizes used by `intersect.c` / `object_get_size` | Hit detection reads them |
| `collision_coords` | Hit points |
| Tick order (advance → move → collide → apply) | Frame-accurate behaviour |
| Fixed-point literals, friction, gravity, terminal velocity | Movement |
| `gs->rand` / global `rand_*` call sequence | Scrap, AI and hazard randomness feed the state hash or affect the AI |
| Object creation order / ids | `object_id` counter, `find_object` lookups |

**Verification method:** run all REC tests and compare per-tick state hashes (`arena_state_hash`) before and after each change. See doc 09, Phase 0.
