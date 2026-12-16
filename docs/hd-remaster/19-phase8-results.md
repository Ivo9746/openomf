# 19 — Phase 8 results: lighting, soft shadows, bloom

Branch `hd/phase8-lighting`, based on the Phase 12 release branch (`8924b215`, tag `hd.1`). Built and tested on
Windows 11 with MSVC 14.44 (Debug and Release) and Mesa 26.3.1 llvmpipe for the screenshot tests.

**No gameplay change.** Light, shadows and bloom are drawn from the render snapshot and from the effects of Phase 7.
The simulation never reads them. The state traces and presentation goldens of the earlier phases are unchanged. The
classic OpenGL3 renderer is unchanged: everything here is a feature of OpenGL3-HD.

**With LIGHTING OFF, SHADOWS CLASSIC and BLOOM OFF the picture is exactly the Phase 12 picture.** The renderer then
takes its old path unchanged. All earlier golden images are still compared pixel for pixel, with these three
switches off.

## Exit gate

| Requirement (Phase 8 plan) | Result |
|---|---|
| Traces and presentation goldens unchanged | All REC, rollback and screenshot tests of Phase 0–12 pass unchanged. |
| Original+, widescreen, interpolation, shot-fx and HD images pixel-identical | The screenshot runners (`RunScreenshotTest.cmake`, `RunSceneTour.cmake`) switch lighting, soft shadows and bloom off unless a test asks for them. Not one earlier golden image changed. This includes the HD tour, which uses the placeholder pack that now has normal maps. |
| New goldens with everything on, one per arena | `shot-light.<REC>` for AIR-HIT and PYROS_DESTRUCT (Stadium), POWERPLANT-WALL-SPLAT (Power Plant), OWN_GOAL (Fire Pit) and THROW_INTERRUPT (Desert). Each runs with the 2× placeholder pack and its normal maps, particles, smooth shake, lighting, soft shadows and bloom, 4 captures each. The Danger Room has no REC. It is covered by a fifth run of the scene tour (`tour.scenes`), which also checks that every scene that is not an arena looks exactly as without lighting. |
| Each option changes the picture | `shot-light-lighting`, `shot-light-shadows` and `shot-light-bloom` (AIR-HIT): the shot-fx setup plus one switch. Each must differ from the shot-fx goldens (`DIFFERENT_FROM`) and match goldens of its own. |
| Rollback also covers lights | Lights are made from the effects' bursts, as a function of the burst and the display time only. A burst exists exactly once after a rollback (the 69 `rollback.<REC>` tests of Phase 7), and so does its light. New unit tests check that a replayed hit gives the same single light and that a hit the rollback undid goes dark. |
| Unit tests: light list, arena table, tone curve | `testing/test_lighting.c`, 7 tests: a hit lights up and fades; rollback (2); the strongest 32 lights are kept; every arena has light and other scenes are never lit; ambient gradient and flicker (deterministic, only dims); the tone curve is the identity up to 0.95, then rises smoothly and stays below white. `openomf_test_main`: 344 of 344. |
| Benchmark: 4K with everything on, ≥ 60 FPS, 99th percentile < 16.7 ms | RTX 3060 Ti, 3837×2160 HD layer (widescreen), lighting, soft shadows, bloom HIGH and particles: **140.7 FPS, 99th percentile 7.29 ms**. That is the same as with everything off. See [Benchmark](#benchmark). |
| Full suite Debug and Release | `ctest -E soak`: 284 of 284 in Release and in Debug. That is the 275 of Phase 12, plus `hdtool.validate-2x`, the 5 `shot-light`, the 3 per-option tests and the lit tour inside `tour.scenes`. |
| CI on Windows and Linux | Commit `82a260f3`: HD regression run 49854702783 passed on Windows and on Linux. HD release run 49854702732 built the installer and ZIP and passed the install test. |

## What changed

| Item | Where | Notes |
|---|---|---|
| Light of effects | `game/presentation/effects.[ch]` | A light per effect type (hit, projectile hit, hazard hit, block, scrap, defeat, destruction): colour, strength, radius, attack, life, height above the event, flicker. `effects_build_lights(time, ...)` gives the lights of a frame and keeps the 32 strongest. |
| Arena light | `game/presentation/lighting.[ch]` | New. A table per arena (scene id): ambient light from the top of the playfield to the floor, key light direction and strength, flicker. Stadium: cool white floodlights. Danger Room: cold and even. Power Plant: blue, flickering with the arcs. Fire Pit: warm from below, flickering like flames. Desert: low warm sun. `lighting_build()` puts the arena light and the effect lights of a frame together. Menus, cutscenes and other scenes that are not arenas are never lit. |
| Renderer interface | `renderer.h`, `video.[ch]`, `video/video_light.h` | Two optional members: `set_lighting` (the light of this frame) and `draw_soft_shadow`. `video_lighting` and `video_light` are the light as renderers see it. |
| OpenGL3-HD | `gl3_hd_renderer.c`, `shaders/hd_sprite.frag`, new `hd_scene.frag`, `hd_bloom_down.frag`, `hd_bloom_up.frag`, `hd_final.frag` | See [How lighting is drawn](#how-lighting-is-drawn). |
| Soft shadows | `classic_render.c` | With SHADOWS SOFT, a soft ellipse under the HAR replaces the original shadow. It gets smaller and lighter as the HAR rises (up to 120 units above the floor) and fades with the HAR's opacity. |
| HD pack | `hd_pack.[ch]` | Optional `<FILE>.normal.ktx2` and `<FILE>.emissive.ktx2` beside the art, with the same layout. `atlas.tsv` is unchanged. A map whose layout differs from its art is logged and not used. |
| hdtool | `tools/hdtool/main.c` | `placeholder ... --normals` writes a normal map per image, made from the shape of the art: its outline rounded like a pillow, with a little relief from its brightness. `validate` accepts `.normal.png` and `.emissive.png` (same size as the art, counted in the texture budget). `pack` packs them into arrays of their own: linear (KTX2 vkFormat 37), premultiplied by the art's alpha. |
| Settings and menu | `settings.[ch]`, `hd_pack.[ch]`, `menu_video.c` | Configuration → HD OPTIONS → **LIGHTING** OFF / ON (default **ON**), **SHADOWS** CLASSIC / SOFT (default **SOFT**), **BLOOM** OFF / LOW / HIGH (default **LOW**). Settings file: `[video] lighting`, `shadows`, `bloom`. The menu still fits on one page. |
| Command line | `main.c`, `engine.[ch]` | `--lighting=off|on`, `--shadows=classic|soft`, `--bloom=off|low|high`. These override the settings. |
| Render target helper | `helpers/render_target.[ch]` | `render_target_bind()`: all bloom levels share one texture unit (the helpers know 16), and the level that is read is bound before each pass. |
| Tests | `testing/test_lighting.c`, `RecTests.cmake`, `RunScreenshotTest.cmake`, `RunSceneTour.cmake` | See [Tests](#tests). |

## How lighting is drawn

Without lighting and bloom, the frame is drawn as in Phase 12. The last pass is `hd_post.frag`, straight to the
screen.

With lighting or bloom in an arena, the frame takes these passes:

1. **Material pass** (lighting only). The sprite instances of the HD layer are drawn a second time, into an RGBA8
   material layer with `pass_mode = 1`. Each texel holds the surface normal (R, G; 0.5 = flat), the emissive
   strength (B) and whether it is lit (A). The HUD writes "not lit". Original sprites without HD art write a flat
   normal. Blending is the same as in the colour pass, so later sprites cover earlier ones in the same way. The
   normal and emissive maps are premultiplied like the art. The shader divides by their alpha after filtering, so
   the edges stay right.
2. **Scene pass** (`hd_scene.frag`, into a half-float image at the HD layer's size). It builds the same picture as
   `hd_post.frag`, then multiplies it by the light:
   `colour × (ambient(y) × key + Σ light × falloff × facing) + colour × emissive × 1.5`.
   - **Ambient:** the arena's top-to-floor gradient.
   - **Key:** the arena's key light, seen only on surfaces with a normal map.
   - **Point lights:** for each light, falloff = (1 − d²/r²)². Distances are measured in 320×200 units, with
     vertical distance scaled by 1.2 for the 4:3 screen.
   - **Facing:** how much more or less a surface faces the light than a flat surface does. It is exactly 1 for a
     flat surface, so art without normal maps gets flat, even light.
   - **Particles** go over the lit picture and may pass white.
3. **Bloom** (`hd_bloom_down.frag` and `hd_bloom_up.frag`; low or high). A dual-filter blur over 5 levels, starting
   at half size. The first step keeps only light brighter than white (soft knee 0.05), so the picture itself never
   glows. Only bright lights and particles that add up past white glow.
4. **Final pass** (`hd_final.frag`, to the screen, with the screen shake). It adds the bloom (low 0.6, high 1.2),
   then applies the tone curve. Brightness up to 0.95 stays exactly as it is. Above that it rolls off smoothly
   towards white instead of clipping: `f(m) = k + (1−k)(1 − e^(−(m−k)/(1−k)))`, with k = 0.95, applied to the
   brightest channel. Bright light keeps its colour.

**Soft shadows** are a special instance in the HD layer. The classic image has no shadow, and the HD layer draws a
black ellipse in the game's draw order. The HARs drawn after it cover it, like any sprite.

**Why the old path stays.** Lighting multiplies every pixel, and the scene pass goes through a half-float image.
Even "light × 1.0" could differ from the Phase 12 picture by rounding. Keeping the old path when everything is off
makes "off" exact. All earlier goldens prove it.

## Tests

| Test | What it checks |
|---|---|
| `shot-light.<REC>` (5) | Everything on with the placeholder pack's normal maps: golden images, unchanged trace. |
| `shot-light-lighting/-shadows/-bloom.AIR-HIT` | One switch on top of the shot-fx setup: golden images, and different from shot-fx. |
| `tour.scenes` | New fifth run, HD with everything on. Arenas (scenes 12–16, the Danger Room included) are compared with `rectests/screenshots-light/tour`, and every other scene must equal the HD run pixel for pixel. |
| `hdtool.validate-2x` | The 2× placeholder pack with normal maps: every frame covered, maps the size of their art, no orphans. |
| Lighting unit tests (7) | See the exit gate. |
| All earlier screenshot tests | Unchanged golden images, with the three new switches off. |

Debug builds found a real problem before it shipped. The first version gave each bloom level its own texture unit
(15–19), but the OpenGL helpers keep a binding cache of 16 units. Release builds wrote past the end of that cache
without a visible effect; Debug stopped on the assert. All bloom levels now share unit 15.

## Benchmark

`--benchmark` as in Phase 4: PYROS_DESTRUCT at normal speed (`--play`), Release, RTX 3060 Ti, 2560×1440 display at
144 Hz, a 1600×900 window, full 2× pack with normal maps, `--hd-render-height=2160`.

| Effects | HD layer | FPS | median | 95% | 99% | max |
|---|---|---|---|---|---|---|
| All off (Phase 12 path) | 2880×2160 | 138.8 | 6.94 ms | 7.08 ms | 7.19 ms | 334.12 ms |
| Lighting, soft shadows, bloom HIGH, particles, smooth shake | 2880×2160 | 141.2 | 6.94 ms | 7.11 ms | 7.27 ms | 182.50 ms |
| The same, widescreen | 3837×2160 | 140.7 | 6.94 ms | 7.14 ms | 7.29 ms | 220.53 ms |

As in Phase 4, the display paces every run at 144 Hz, and the extra passes do not push a single frame past that.
The target (60 FPS, 99th percentile under 16.7 ms) therefore has a wide margin. The pure GPU time of the passes is
hidden by this pacing and was not measured separately. The slow single frames (max) are texture arrays loading the
first time they are used. Their normal maps now load with them, as noted in Phase 4.

## Known gaps and decisions for later phases

- **Lighting works in sRGB values, not linear light.** This matches the composite of Phase 4, and keeps the arenas'
  look close to the original. Real HD art may want linear lighting. That needs the whole HD composite in linear
  space.
- **No real normal or emissive maps yet.** The placeholder normal maps are made from the art's shape. They show the
  pipeline works, not how finished art will look. Emissive maps are supported end to end, but no art has them yet.
  The loose-file placeholder mod (`tools/hdplaceholder`, used by the `rec-hd` tests) has no maps.
- **The material pass draws every HD instance a second time.** Cheap for sprite counts of OMF. A renderer with
  multiple render targets could write colour and material in one pass.
- **Light tables are hand-tuned.** The light of effects and arenas is kept subtle (strength 0.35–1.0, ambient
  within ±10%). Values may change after play-testing, which only changes the lighting goldens.
- **Lighting is for arenas only.** Menus, the mech lab, cutscenes and scoreboards are drawn as before.
- **The soft shadow is an ellipse**, not the shape of the HAR. It is placed at the floor line of the arena.

## How to run

```
openomf --force-renderer=OpenGL3-HD --lighting=on --shadows=soft --bloom=high
openomf --force-renderer=OpenGL3-HD --hd-pack=<build>/hd-Release/atlas-2x --hd-render-height=2160 --bloom=high --benchmark --play rectests/PYROS_DESTRUCT.REC
hdtool placeholder <resources> <pack dir> 2 --normals
ctest -C Release -L light --output-on-failure
```
