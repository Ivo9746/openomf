# 08 — Recommended HD Renderer Architecture

## 1. Principles

1. **The simulation is the only source of truth.** The renderer reads an immutable snapshot and never writes to simulation state.
2. **Classic mode stays byte-identical.** The existing GL3 indexed renderer remains available, unmodified in behaviour, as "Original (1994)".
3. **HD art never reaches collision.** Original surfaces stay attached to simulation objects; HD textures live in a renderer-side cache keyed by frame identity.
4. **Presentation has its own time, RNG and objects.** Particles, lights and sparks aren't `object`s, don't use `gs->rand` or `rand_*`, and aren't cloned for rollback. *(Phase 7, [doc 17](17-phase7-results.md): effects are matched across rollbacks by event key instead, like sounds; particles use a hash of the key, not a generator.)*
5. **Everything can be switched on and off independently** (HD sprites, widescreen, lighting, particles, interpolation, post-processing), so each can be verified on its own.

## 2. Seam work in the existing code (before any HD feature)

| Today | Change to |
|---|---|
| `object_render()` calls `video_draw_full()` during traversal | `game_state_build_snapshot()` fills a **render snapshot** after each dynamic tick; renderers consume the snapshot |
| `object_render()` writes `obj->cur_surface` | Removed from render; resolved in the snapshot builder |
| Screen shake: `video_move_target()` from `game_state_dynamic_tick` | Snapshot carries `shake_h/shake_v`; the renderer applies the offset |
| Trail ghosts created as game objects (`har.c:2072`) | Leave the simulation as is (classic parity); the HD renderer may draw its own trails and hide the classic ghosts by flag |
| HUD progress bars ticked in `arena_dynamic_tick` | Snapshot carries health/endurance values; HUD animation runs in presentation time (the classic HUD keeps the current path) |
| `har_install_hook` events used only by arena/AI | Also forwarded to a **presentation event queue** (hit at point, block, wall slam, land, KO, projectile spawn/destroy, hazard), tagged with a tick and suppressed for `offscreen` and replay states |
| Collision reads `sprite->data`, which mods replace | Split into `sprite->data` (original, always) and an HD handle resolved by the renderer (doc 06 §4) |

### Render snapshot (per dynamic tick, double-buffered)

```c
typedef struct {
    uint32_t object_id;          // stable across ticks → interpolation pairing
    uint8_t  layer;              // BOTTOM / MIDDLE / TOP / HAR passive / HAR active
    frame_key frame;             // {source, anim_id, sprite_index, fingerprint}
    vec2pt   pos;                // fixed-point origin (interpolated by renderer)
    int8_t   direction; uint8_t flip;
    vec2i    o_correction; float x_percent, y_percent;
    uint32_t effects;            // EFFECT_* bits
    uint8_t  opacity, pal_offset, pal_limit, player_id;
    bool     casts_shadow;
} snap_object;

typedef struct {
    uint32_t tick; int scene_id; int ms_per_tick;
    int shake_h, shake_v;
    snap_object objects[MAX_SNAP_OBJECTS]; int count;  // fixed capacity, no per-frame malloc
    hud_values hud;              // health, endurance, names, score, round, timers
    palette_fx palette;          // flash/fade intensity per HAR and scene, derived from vga_state
} render_snapshot;
```

The engine keeps `prev` and `curr` and passes `alpha = dynamic_wait / ms_per_dyntick` to the renderer.

## 3. HD renderer plugin `opengl3_hd`

A new plugin next to `opengl3`. It starts on OpenGL 3.3 core, the same baseline as the classic renderer, and uses 4.x features only when available.

Passes, all in an HDR (RGBA16F) framebuffer at native output resolution:

| # | Pass | Notes |
|---|---|---|
| 1 | **Background / 2.5D arena** | Layered parallax planes plus an optional depth/height map per arena. A small camera parallax is driven by the HAR midpoint and the shake. The gameplay plane stays fixed. |
| 2 | **Shadows** | Contact shadows projected from the sprite alpha onto the floor plane (`ARENA_FLOOR`). Soft, with a direction from the arena's key light. Replaces the ¼-height remap shadow. |
| 3 | **Sprites** | RGBA texture-array atlas, premultiplied alpha, instanced quads. A shader re-implements `colormask` player recolouring, translucency, glow/saturate and flashes from `palette_fx`. Frames with no HD art fall back to the original indexed sprite, upscaled through the palette resolve. Mixed scenes therefore always render. |
| 4 | **Lighting** | 2D normal-mapped lighting: one arena key light, an ambient term, and N dynamic point lights from presentation events (hits, explosions, fire pit, electric walls). Clustered or tiled when N is large. |
| 5 | **Particles & impacts** | GPU-instanced particle system with its own RNG, driven by the event queue: hit sparks, debris, smoke, fire, electric arcs, explosions. Fully independent of the simulation's scrap objects (classic scrap can be hidden in HD mode). |
| 6 | **Post** | Bloom (emissive), tone mapping, colour grading per arena, optional film grain, optional CRT. |
| 7 | **HUD** | Separate high-resolution overlay pass in screen space: vector/SDF fonts, safe-area anchors, data from `snapshot.hud`. The classic HUD stays available. |

## 4. Coordinate system and widescreen

- The **logical playfield stays 320×200**. The camera maps logical units to pixels with `scale = output_height / 200`.
- 16:9 at a height of 200 is 355.6 logical units wide, so about **18 logical units are added on each side**. *(Correction in Phase 5: this assumes square pixels. The game shows 320×200 at 4:3, so 16:9 adds 53 units on each side; see [doc 15](15-phase5-results.md#how-much-wider).)* The renderer fills them with extended background art (HD packs supply wider backgrounds; classic backgrounds get mirrored or extended edges as a fallback). Walls, collision, AI and panning are unchanged. Gameplay objects can't enter the extra area, because the walls are at 20 and 300.
- Menus and cutscenes are pillarboxed with decorative side panels unless HD art supplies wide versions.

| Output | Scale | HD sprite authoring scale (recommended) |
|---|---|---|
| 1920×1080 | 5.4× | 6× |
| 2560×1440 | 7.2× | 6× (8× optional) |
| 3840×2160 | 10.8× | 8× or 12× (depends on texture budget) |

The scale is configurable: packs can ship 4×, 6× and 8× tiers, and the renderer picks the closest tier at or above the needed scale and mip-maps down.

## 5. Interpolation & frame pacing

- Positions, shadows, shake, parallax and HUD values are interpolated between `prev` and `curr` snapshots, paired by `object_id`. Objects that are new or have teleported (distance > threshold, or the `e` tag) snap instead.
- Sprite frames always show `curr` (doc 05 §6). Artist in-between sub-frames are optional and keyed by `alpha`.
- Rendering runs at the display refresh rate (60/120/144/…), with vsync or a frame limiter. The simulation keeps using `engine.c` timing.
- **Input latency:** rendering `curr` interpolated toward the future isn't possible; interpolating between `prev` and `curr` adds up to one tick (≈ 28 ms) of visual latency. Offer an "interpolation off" option for competitive players. *(Phase 6, [doc 16](16-phase6-results.md): positions are interpolated; shake and HUD values are not, and the jump limit is 32 units.)*

## 6. Performance & memory plan

- **No per-frame heap allocation.** Fixed-capacity snapshot arrays, a persistently mapped instance buffer (ring-buffered), and pre-allocated particle pools.
- **Textures:** BC7 albedo + BC5 normals in texture arrays. Each scene loads its own BK set plus two HARs. *A frame-count inventory (exporter, Phase 3) gives the real budget.* As a planning guess, a single HAR with a few hundred frames at 6× can easily exceed 100 MB uncompressed, so compression and per-scene streaming are required, not optional.
- **Batching:** one instanced draw per material/blend group, not 2048-quad triangle fans.
- **Targets:** 1080p at 60 Hz on integrated GPUs (effects scaled down), 1440p/4K at 60 Hz or more on mid-range discrete GPUs. Measured by the automated benchmark scene (doc 07 §3).

## 7. Modes exposed to the player

| Mode | Renderer | Content |
|---|---|---|
| Original (1994) | `opengl3` (existing) | Pixel-exact; existing scalers (none/bilinear/CRT) |
| Original+ | `opengl3_hd` | Original sprites, widescreen extension, interpolation, optional lighting/particles |
| HD | `opengl3_hd` | HD packs, full effects, modern HUD |

Switching modes doesn't affect the simulation, replays or netplay compatibility.

## 8. Why not Brief B's WebGL2/Tauri stack (for now)

The design above is API-neutral at the snapshot boundary. If a WebGL2/Tauri front end is wanted later, the same snapshot can be produced by the C simulation compiled to WebAssembly and consumed by a TypeScript renderer, so the gameplay code isn't rewritten. Doing that first would add a second platform layer before the HD renderer has proven the art pipeline.
