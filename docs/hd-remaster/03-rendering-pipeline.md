# 03 — Rendering Pipeline

## 1. Layers

```
game code ──> video.h API (video_draw*, video_render_prepare/finish, video_move_target, render_area)
                 │
                 ▼
          video.c: picks a renderer plugin by name/availability; forwards calls
                 │
     ┌───────────┴───────────┐
 opengl3 plugin           null plugin (headless; REC tests, pytest)
 (gl3_renderer.c)
                 ▲
 vga_state.c: base palette, 19 remap tables, per-frame palette transform callbacks, damage tracking
```

Renderer plugins are compiled in through `OMF_VIDEO_RENDERERS` (CMake) and chosen at runtime (`settings.video.renderer`, `--force-renderer`).

## 2. Draw submission

- Each draw is a **surface** (indexed pixels, `vga_pixel` = `uint16_t` with the extended 1024-colour palette, default on) plus a rect and parameters: remap offset/rounds, palette offset/limit, opacity, flip, and option bits `SPRITE_REMAP | SPRITE_SHADOW | SPRITE_INDEX_ADD | SPRITE_TRANSLUCENT`.
- **Coordinates are integers in 320×200 space**, computed by `object_render()` (`object.c:353`):
  - `x = pos.x + (sprite.pos.x + o_correction.x) * x_percent`, mirrored when facing left or flipped
  - `y = pos.y + (sprite.pos.y + o_correction.y) * y_percent`
  - `w,h = surface.render_w/h * percent`
- **Draw order** (`game_state_render`): scene background → BOTTOM layer → all shadows → inactive HARs → MIDDLE → active HARs → TOP → scene overlay (HUD, menus) → debug → OSD → console.

## 3. OpenGL 3.3 renderer (`src/video/renderers/opengl3/`)

| Stage | Detail |
|---|---|
| Texture atlas | One 2048×2048 `GL_R16UI` (or R8UI) integer texture. Surfaces are packed on first use (`sprite_packer`), keyed by `surface->guid`, and **reset on every scene change**. |
| Batching | `object_array`: a mapped VBO holding up to **2048 quads per frame**, drawn as triangle fans with `glMultiDrawArrays`, split into batches whenever the blend mode changes. |
| Pass 1 — paletted framebuffer | `palette.frag` draws into an `RGBA16` FBO at `320·fb_scale × 200·fb_scale`. Each channel stores a different index stream, selected with `glColorMask` per blend mode: **R** base index, **G** remap code, **B** translucent index, **A** additive index. Opacity is done as an ordered-noise **dither/discard** mimicking the original row-noise. Shadows take 4 vertical samples for coverage and use `GL_MAX` blending. |
| Pass 2 — resolve | `rgba.frag` decodes the channels: add index → translucency (brightness-ramp maths for indices < 0x80) → *n* rounds through the remap table → palette lookup (1024×1 texture) → `RGBA8` FBO. |
| Pass 3 — scale | `scalers/none`, `bilinear` or `crt` shader to the window viewport. Aspect is **4:3 letterboxed or stretched**; screen shake is a viewport offset. |
| Present | `SDL_GL_SwapWindow`, vsync optional, optional frame limiter (`SDL_Delay`). |
| Offscreen capture | `render_area_prepare/finish` reads back the R channel (indices) to build a surface. Used by the newsroom HAR screencaps (`har_screencap.c`). |

## 4. Palette state (`vga_state.c`)

- **Base palette** comes from the scene BK (up to 8 palettes per BK, one picked per arena) plus menu colours. The HAR colour ranges come from the pilots' chosen colours (`sd_pilot_set_player_color`).
- **Remap tables** (19 × 1024) come from the BK. They implement shadow darkening, glow and saturation.
- **Palette transforms** are callbacks registered every tick by objects and scenes: crossfade darkening, HAR hit flashes and positional lighting (`har_palette_transform`), `bp*` animation-tag palette effects, arena-specific transforms. They mutate a working copy and mark dirty ranges, and dirty ranges are uploaded to the GPU palette texture.

## 5. Visual effects as currently implemented

| Effect (source) | Implementation |
|---|---|
| Player 1/2 robot colours | Palette ranges per player (`pal_offset`/`pal_limit` per object) |
| Shadow under objects | `object_render_shadow`: sprite drawn at ¼ height at `ARENA_FLOOR`, coverage written as a remap code (darken the background below) |
| Translucent (Shadow HAR, Chronos stasis) | `SPRITE_TRANSLUCENT` → resolve-pass brightness ramp |
| Glow / saturate (`EFFECT_GLOW`, `EFFECT_SATURATE`) | Remap rounds 1 or 10 at offset 3 |
| Fade-in/out (`blend_start/finish`) | Dithered discard |
| Hit flash, positional lighting, `bp*` tags | Palette transforms |
| Trails (`EFFECT_TRAIL`) | `har_tick` spawns ghost **game objects** from a per-HAR cache (`har.c:2072`) |
| Screen shake | `video_move_target` → viewport offset |
| Credits additive (`bg` tag) | `SPRITE_INDEX_ADD` + `FBUFOPT_CREDITS` |

## 6. HUD and UI

- `arena_render_overlay()` draws health and endurance `progressbar` components, pilot and HAR names (`text_draw`), score texts and ping, plus the pause menu (`gui_frame_render`). Portraits are game objects on the TOP layer.
- All UI is positioned in absolute 320×200 coordinates, uses bitmap fonts (`CHARSMAL.DAT`, `GRAPHCHR.DAT`, `NETFONT*.PCX`), and is drawn through the same indexed pipeline.
- The progress-bar animation state is ticked from `arena_dynamic_tick`, so it's in simulation time.

## 7. Limits relevant to the remaster

1. **Indexed-only pipeline.** True-colour, alpha-blended art can't be represented.
2. **A fixed 320×200 logical framebuffer** that is integer scaled. `fb_scale` multiplies the FBO size, so HD sprites only gain resolution if `fb_scale` is high. At 4K that means a 12× FBO (3840×2400 RGBA16 + RGBA8).
3. **Atlas capacity.** One 2048² atlas, reset per scene. HD sprites at 4×–8× won't fit, and `atlas_insert` just logs an error and drops the sprite.
4. **2048 quads per frame** and per-object `video_draw_full` calls. That's enough for the original but tight for particle-heavy effects.
5. **4:3 or stretch only.** Widescreen isn't supported.
6. **No depth, lighting, post-processing or HDR stages.**
7. **Screenshots read pixels synchronously** (`glReadPixels`), with a TODO for PBOs.

## 8. What's worth keeping

- The **plugin interface** and the **null renderer** (headless tests).
- The **classic GL3 renderer, unchanged**, as the "Original 1994" mode required by both briefs.
- The palette/remap state machine. The HD renderer reads the same `vga_state`, for example to work out "flash intensity" for a HAR, rather than duplicating the logic.
