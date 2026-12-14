# 15 — Phase 5 results: widescreen

Branch `hd/phase5-widescreen`, based on the Phase 4 branch (`508eb5a3`). Built and tested on Windows 11 with
MSVC 14.44 (Debug and Release), Mesa 26.3.1 llvmpipe for the screenshot tests, and an NVIDIA RTX 3060 Ti for the
checks by eye.

**No gameplay change.** Widescreen is a feature of the OpenGL3-HD renderer only, and it is **off by default**.
The simulation, the state traces and every golden from Phase 0–4 are unchanged. The classic OpenGL3 renderer
ignores everything that is new here.

## Exit gate

| Requirement (doc 09) | Result |
|---|---|
| No gameplay object visible outside the walls in any REC | Guaranteed by construction: in a wide arena every playfield draw (sprites, shadows, scrap, projectiles) is clipped with a scissor to the original 320 units. Only the background and the HUD reach the extra area. The renderer counts the draws that were cut off and logs the count when it closes. Over the 12 shot RECs, 2 to 228 draws per REC reached beside the playfield and were clipped. These are draws the original 4:3 frame cut off too, so in no REC is anything shown that the original did not show. |
| Golden images for 16:9 | `shot-wide.*`: the 12 shot RECs at 640×360 (16:9), 4 ticks each, against `rectests/screenshots-wide/`. `tour.scenes` adds a fourth run: all 17 scenes in widescreen, against `rectests/screenshots-wide/tour/`. The state trace of every wide run must equal the 4:3 trace. |
| REC/hash suite unchanged | `ctest -E soak`: 188 of 188 tests pass in Debug and in Release. That is the 176 of Phase 4 plus the 12 `shot-wide` tests. |

## How much wider

Doc 08 §4 says 16:9 adds about 18 units on each side. That figure assumed square pixels and is wrong. The game
shows 320×200 at 4:3, so one logical unit is 1.2 times as tall as it is wide: the screen is 320 units wide and 240
units tall in square terms. A window of width W and height H therefore shows `240 × W / H` units, and the
extension on each side is

```
E = (240 × W / H − 320) / 2,   clamped to 0 … 120
```

| Window | Units wide | E (each side) |
|---|---|---|
| 4:3 | 320 | 0 |
| 16:10 | 384 | 32 |
| 16:9 | 426 | **53** |
| 21:9 | 560 | **120** (the bound) |
| wider than 21:9 | – | 120, with black bars beside it |

Doc 08 now points to this table.

## What changed

| Item | Where | Notes |
|---|---|---|
| Wide frames | `video/enums.h`, `game_state.c` | The game marks arena frames with the new framebuffer option `FBUFOPT_WIDE`. Every other scene stays 4:3 and is pillarboxed. |
| Anchors | `video/enums.h`, `video.[ch]`, `renderer.h` | New optional renderer callbacks: `set_anchor(anchor, amount)` and `draw_background(surface)`. `video_set_anchor()` picks PLAYFIELD (default), LEFT, CENTER or RIGHT. A renderer without the callbacks ignores them; `video_draw_background()` then falls back to `video_draw(bg, 0, 0)`. `video_find_renderer()` now clears the renderer struct first, so callbacks of a previous renderer cannot stay behind. |
| HUD | `arena.c`, `score.[ch]` | The overlay sets an anchor before each part: bars, names and pings of player 1 to the LEFT, of player 2 to the RIGHT, and CENTER for the rest. The draw order is unchanged. Score texts that fly towards the score move with their own `amount` (`1 − position`), so they start at the hit and end at the anchored score. |
| HUD objects | `object.[ch]`, `render_snapshot.[ch]`, `classic_render.c` | Round tokens and pilot portraits are game objects, not overlay draws. They get a presentation-only field `hud_anchor`, copied into the render snapshot. It is not part of the state hash. |
| Renderer | `gl3_hd_renderer.c`, `object_array.[ch]`, `hd_sprite.frag` | Described [below](#how-a-wide-frame-is-drawn). |
| Settings | `settings.[ch]`, `hd_pack.[ch]` | `[video] widescreen` (default off). It only applies with OpenGL3-HD and ASPECT 4:3. |
| Menu | `menu_video.[ch]`, `menu_configuration.c` | Configuration → **HD OPTIONS**, a new submenu with HD ART (moved from the video menu) and WIDESCREEN. The video menu was full: with one more row its 119-pixel frame squeezed the rows over its title. WIDESCREEN applies from the next frame. |
| Command line | `main.c`, `engine.[ch]` | `--widescreen` switches widescreen on for this run. `--window <w>x<h>` sets the window size for this run (used by the tests). |
| Tests | `RecTests.cmake`, `RunScreenshotTest.cmake`, `RunSceneTour.cmake` | Described [below](#tests). |

## How a wide frame is drawn

- **View.** For a wide frame the renderer resizes the classic framebuffers to `(320 + 2E) × 200` (times the
  framebuffer scale) and sets the projection to `ortho(−E, 320 + E, 200, 0)`. Game coordinates stay as they are:
  x = 0 is still the left edge of the original screen. The HD sprite shader gets the offset as `origin_x`.
- **Background.** `draw_background` draws the arena background at x = 0 and a horizontally mirrored copy on each
  side (x = −320 and x = 320). Mirroring keeps the edges seamless. It is the fallback that doc 08 names; wider
  HD backgrounds can replace it later.
- **Playfield clipping.** Each draw is recorded with its clip state. Draws of the playfield are clipped with a
  scissor to the original 320 units, in the classic pass and in the HD layer. Runs of draws with the same clip
  state become segments (at most 256 per frame), so the draw batching stays the same. `object_array` gained
  `object_array_begin_at()` and `object_array_get_batch_until()` to draw a range of the array.
- **Anchors.** LEFT moves a draw by −E, RIGHT by +E, CENTER does not move it. Anchored and background draws are
  not clipped.
- **Screen shake** moves the view by `viewport width / view width` pixels per unit, as before.
- **Captures.** Captures of the render area (the newsroom screenshots) are always 4:3.
- **Window.** The game viewport takes the aspect `view width : 240` when E > 0, so a 16:9 window is filled and a
  wider one gets bars.

## Tests

- `shot-wide.<NAME>` (labels `shot` and `wide`, only with Mesa): the 12 shot RECs through OpenGL3-HD without a
  pack, with `--widescreen --window=640x360`, against `rectests/screenshots-wide/<NAME>/`. The state trace must be
  the same as without widescreen.
- `tour.scenes` has a fourth run, `wide`: the scene tour in widescreen against `rectests/screenshots-wide/tour/`.
  Menus must come out pillarboxed and arenas wide. The run also checks the renderer's log line
  `widescreen view, N units beside the playfield`.
- `OMF_UPDATE_GOLDENS=1` rewrites the wide goldens as well. The goldens take about 5.2 MB.
- **Long paths.** The wide goldens under the worktree reached 262 characters, past the Windows limit of 260 for
  `imgdiff`. Both test scripts now copy the golden into the short work folder first and compare that copy.

## Checks by eye

On the GPU at 1280×720 (16:9) with POWERPLANT, AIR-HIT and OWN_GOAL: the HUD sits at the edges, the round tokens
next to the bars, and the mirrored background joins without seams. At 1680×720 (21:9) with PYROS and the HD pack
the bound of 120 units works.

## Known gaps and decisions for later phases

- **The mirrored background is visible as a mirror**, most of all at 21:9, where 120 units of each side are a
  mirror image. Real HD packs need wide background art. That needs the background images in the pack first
  (open since Phase 4).
- **Animated background objects stop at the edge.** Fire, lights and other BK animations are playfield objects,
  so they are clipped. The extra area shows only the static background image.
- **HUD text over busy mirrored areas** can be harder to read, for example the score over the mirrored stadium
  lights.
- **The noise dither** of the palette shader is computed in view coordinates, so in a wide frame its pattern is
  shifted by E against 4:3. It cannot be seen by eye.
- **Debug texts of the arena** (hitbox and state overlays) are not anchored.
- **Classic renderer.** OpenGL3 stays 4:3. Widescreen there would need the same view and clipping work in the
  classic renderer, which Brief A leaves unchanged.

## How to run

```
openomf --force-renderer=OpenGL3-HD --widescreen
openomf --force-renderer=OpenGL3-HD --widescreen --window=1680x720 --hd-pack=<build>/hd-Release/atlas-2x
ctest -C Release -L wide --output-on-failure
```
