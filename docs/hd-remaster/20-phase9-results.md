# 20 — Phase 9 results: parallax arenas, arena ambience, glowing hazards

Branch `hd/phase9-arenas`, based on Phase 8 (`8e2e8743`). Built and tested on Windows 11 with MSVC 14.44 (Debug and
Release) and Mesa 26.3.1 llvmpipe for the screenshot tests.

**No gameplay change.** Parallax layers, ambience and the glow of hazards are drawn from the render snapshot. The
simulation never reads them. The state traces and presentation goldens of the earlier phases are unchanged. The
classic OpenGL3 renderer is unchanged: everything here is a feature of OpenGL3-HD.

**With PARALLAX OFF and AMBIENT OFF the picture is exactly the Phase 8 picture.** The renderer then never looks at the
parallax layers, and no particle or light is added. All earlier golden images are still compared pixel for pixel, with
these two switches off. This includes the HD tour, whose placeholder pack now has parallax layers.

## Exit gate

| Requirement (Phase 9 plan) | Result |
|---|---|
| Traces and presentation goldens unchanged | All REC, rollback and screenshot tests of Phase 0–8 pass unchanged. |
| Earlier golden images pixel-identical | The screenshot runners (`RunScreenshotTest.cmake`, `RunSceneTour.cmake`) switch parallax and ambience off unless a test asks for them. Not one earlier golden image changed. |
| Parallax never moves the playfield | Only the layer instances of the background are moved. `draw_background()` adds them, and nothing else in the renderer reads their offset. The offset is `hd_parallax_shift(depth, shake)` (`hd_pack.c`). A unit test checks that a layer at depth 1 (the playfield) is never shifted, that on screen a layer moves by depth × shake, and that it never moves past the playfield or against the shake. Object positions come from the snapshot, which parallax does not touch. The state trace of every `shot-arena` run equals the trace without parallax. With the screen at rest, the layers line up with the original background (scene tour). The placeholder layers are that background, scaled up with Scale2x. |
| Hazard visuals line up with the hazard hits in the RECs | `hazard.<REC>` (OWN_GOAL, POWERPLANT-WALL-SPLAT, THROW_INTERRUPT) runs each REC with `--hazard-check`. For every hazard hit (`PRESENTATION_EVENT_HIT_HAZARD`), a hazard must be drawn at the point of impact, in the tick of the hit or the tick before. The glow and light of hazards are made from those same snapshot objects, so they appear and disappear in the same ticks as the hazards. OWN_GOAL: the fireball hits once, in tick 270 at (223, 137), where it is drawn. Hazards are drawn in 821 ticks. POWERPLANT-WALL-SPLAT: hazards in 14 ticks, none hits. THROW_INTERRUPT: hazards in 210 ticks, none hits. These are the only hazard hits in all RECs. The flash of the hit itself is the Phase 7 hazard-hit effect, started in the tick of the event. The effects traces of the rollback tests check that. |
| New goldens per arena | `shot-arena.<REC>` for AIR-HIT and PYROS_DESTRUCT (Stadium), POWERPLANT-WALL-SPLAT (Power Plant), OWN_GOAL (Fire Pit) and THROW_INTERRUPT (Desert). Each runs the lighting setup of Phase 8 plus `--parallax=on --ambient=high`. Each must differ from its lighting images, and its trace stays the same. `shot-arena.POWERPLANT-WALL-SPLAT-wide` does the same in a widescreen view, where the layers are also mirrored beside the playfield. The Danger Room has no REC. A sixth run of `tour.scenes` covers it, and also checks that every scene that is not an arena looks exactly as before. 29 new golden images in `rectests/screenshots-arena/`. |
| Unit tests | `testing/test_hd_pack.c`, 4 new tests: parsing `parallax.tsv`, malformed lines rejected (with no parallax at all, and the sprites still found), the shift above, and configuration. `testing/test_arena_fx.c`, 5 new tests: ambience is a function of scene and time only (the same frame twice is the same picture, whatever came between); no ambience outside arenas or when OFF, and LOW draws fewer particles than HIGH; particles stay sane and near the screen; object bounds as `classic_render_object()`, also mirrored; hazards glow and light up in the middle of their sprite, and other objects do not. `openomf_test_main`: 353 of 353. |
| Benchmark: 4K with everything on | RTX 3060 Ti, 2880×2160 HD layer, everything of Phase 8 plus parallax and ambience HIGH: **140.9 FPS, 99th percentile 7.55 ms**. In widescreen (3837×2160): 140.7 FPS, 7.38 ms. That is the same as with everything off. See [Benchmark](#benchmark). |
| Full suite Debug and Release | `ctest -E soak`: 293 of 293 in Release and in Debug. That is the 284 of Phase 8, plus the 3 `hazard` tests and the 6 `shot-arena` tests. The arena run of the tour is inside `tour.scenes`. |
| CI on Windows and Linux | Commit `c8ceaa9d`: HD regression run 49898930402 passed on Windows and on Linux. HD release run 49898930373 built the installer and ZIP and passed the install test. |

## What changed

| Item | Where | Notes |
|---|---|---|
| Parallax layers in the HD pack | `hd_pack.[ch]` | Optional `parallax.tsv` beside `atlas.tsv`. One line per layer, back to front: the fingerprint of the original background, texture array, layer, x, y, width, height, and depth in thousandths (1000 = the playfield). Up to 8 layers per background and 16 backgrounds. Each layer covers the whole background; its transparent parts show the layers behind it. A malformed file is logged and gives no parallax. `hd_pack_find_parallax()`, `hd_pack_parse_parallax()` (for tests), `hd_parallax_shift()`. |
| Drawing the layers | `gl3_hd_renderer.c`, `shaders/hd_sprite.frag` | See [How parallax is drawn](#how-parallax-is-drawn). |
| Arena ambience and glowing hazards | new `game/presentation/arena_fx.[ch]` | See [Ambience and hazards](#ambience-and-hazards). |
| Hazards in the snapshot | `render_snapshot.[ch]` | `snap_object.hazard`: an object on the hazard layer that is not a HAR (fireballs, arcs, bombs). It is set as `debris` was in Phase 7. |
| Engine | `engine.c` | Ambience and hazard particles are drawn with the effect particles. Hazard lights are added to the frame's lights after the lights of effects (lighting on). `--hazard-check` for the tests. |
| hdtool | `tools/hdtool/main.c`, `inventory.[ch]` | `placeholder ... --parallax`: the 5 arena backgrounds, scaled up with Scale2x and cut into 3 layers. The far layer is all of it (depth 0.4). The middle layer runs from row 90 down (depth 0.7). The floor runs from row 150 down (depth 1.0). The middle and floor layers have soft edges. They go to `parallax/<SCENE>/layerN.png`, listed in `parallax/<SCENE>/layers.tsv`. `validate` checks their size against the background at the pack's scale and counts them as used. `pack` writes `PLX-<SCENE>.ktx2` (the layers one above the other, sRGB, premultiplied) and `parallax.tsv`, with the background fingerprint taken from the game's own BK file. |
| Settings and menu | `settings.[ch]`, `hd_pack.[ch]`, `menu_video.c` | **PARALLAX** OFF / ON (default **ON**) and **AMBIENT** OFF / LOW / HIGH (default **LOW**). Settings file: `[video] parallax`, `ambient`. With them, HD OPTIONS no longer fitted its frame, so it is now two pages; see the next row. |
| HD OPTIONS on two pages | `menu_video.c` | Configuration → HD OPTIONS has HD ART, WIDESCREEN, SMOOTH MOTION and **EFFECTS**. EFFECTS opens HD EFFECTS: PARTICLES, SHAKE, LIGHTING, SHADOWS, BLOOM, PARALLAX and AMBIENT. No option was removed. SCREEN SHAKE is now called SHAKE. In Phase 8, "SCREEN SHAKE SMOOTH" was already too wide: it wrapped onto two lines over the PARTICLES row. Both pages now fit their frame (checked in screenshots). |
| Command line | `main.c`, `engine.[ch]` | `--parallax=off|on` and `--ambient=off|low|high` override the settings. `--hazard-check` is for regression tests. |
| Tests | `testing/test_arena_fx.c`, `testing/test_hd_pack.c`, `RecTests.cmake`, `RunRecTest.cmake`, `RunScreenshotTest.cmake`, `RunSceneTour.cmake` | See [Tests](#tests). |

## How parallax is drawn

The classic image still gets the original background, because what is drawn over it depends on the palette under
it. In the HD layer, a background that has layers in the pack is drawn as those layers instead of its own image. This
happens only with PARALLAX ON.

- **Depth.** The screen shake moves the whole final picture. Each layer is therefore drawn shifted back by
  (1 − depth) × shake. On screen it moves by depth × shake: the floor (1.0) moves with the robots, and the far wall
  (0.4) moves less than half as much. The playfield, the robots, effects and the HUD are never shifted.
- **Edges.** A layer moved against the shake would show its edge. Each layer's quad is 24 units larger than the
  background on every side (`BACKDROP_MARGIN`, instance flag 128). The shader mirrors the art into that margin, the
  same way the widescreen view mirrors the background beside the playfield. Shakes up to 24 units show no edge.
- **Widescreen.** The layers are drawn mirrored beside the playfield as well, before the middle copy, so the middle
  copy's margin covers them seamlessly.
- **Palette.** Each layer is coloured through the original background pixel under it, like all HD art. Fades and
  palette effects of the arena still apply.
- **Lighting.** The layers go through the material pass like other HD art, so the arena light falls on them. A pack
  may give the layer arrays normal and emissive maps (`PLX-<SCENE>.normal.ktx2`, `.emissive.ktx2`).

## Ambience and hazards

`arena_fx_build()` returns the particles of one frame. `arena_fx_lights()` returns the lights of the hazards. Both are
functions of the snapshot and the display time only. They have no state from one frame to the next and use no random
numbers of the game. An ambient particle is born at a steady rate. Where it starts, how it moves, and its colour come
from a hash of its number, so a frame looks the same at any frame rate and after a rollback.

| Arena | Ambience | Hazard glow and light |
|---|---|---|
| Stadium | dust motes drifting down through the floodlights | warm white |
| Danger Room | low haze over the floor | cold blue-white |
| Power Plant | blue motes, and sparks jumping off the machines now and then | blue |
| Fire Pit | embers rising from the grates, heat haze | orange-red |
| Desert | sand blown across the dunes | warm yellow |

A hazard (fireball, arc, bomb) gets a soft, slightly flickering glow in the middle of its sprite, and sparks flying
off it. With LIGHTING on, it also gets a light that lights up the arena around it. LOW draws half of the ambient
particles and sparks; HIGH draws all. Scenes that are not arenas get nothing.

## Tests

| Test | What it checks |
|---|---|
| `hazard.<REC>` (3) | Every hazard hit happens where a hazard is drawn, in that tick or the one before. The REC must show hazards, and OWN_GOAL must hit with one. The trace and presentation events must equal the goldens. |
| `shot-arena.<REC>` (5) | Lighting setup plus parallax and ambience HIGH: golden images, an unchanged trace, and different from the lighting images. |
| `shot-arena.POWERPLANT-WALL-SPLAT-wide` | The same in a widescreen view, with the layers mirrored beside the playfield. |
| `tour.scenes` | New sixth run with parallax and ambience. Arenas (scenes 12–16) are compared with `rectests/screenshots-arena/tour`, and every other scene must equal the HD run pixel for pixel. The log must show the pack's parallax layers of all 5 arenas. |
| `hdtool.placeholder-2x`, `validate-2x`, `pack-all` | The 2× placeholder pack now has parallax layers too. They are validated and packed with the rest. |
| Unit tests (9) | See the exit gate. |
| All earlier screenshot tests | Unchanged golden images, with the two new switches off. |

## Benchmark

`--benchmark` as in Phase 8: PYROS_DESTRUCT (Stadium) at normal speed, Release, RTX 3060 Ti, 2560×1440 display at
144 Hz, a 1600×900 window, full 2× pack with normal maps and parallax layers, `--hd-render-height=2160`.

| Effects | HD layer | FPS | median | 95% | 99% | max |
|---|---|---|---|---|---|---|
| All off | 2880×2160 | 137.8 | 6.94 ms | 7.15 ms | 7.34 ms | 391.83 ms |
| Phase 8 effects (particles, smooth shake, lighting, soft shadows, bloom HIGH) | 2880×2160 | 140.4 | 6.94 ms | 7.19 ms | 7.38 ms | 236.72 ms |
| The same plus parallax and ambience HIGH | 2880×2160 | 140.9 | 6.94 ms | 7.23 ms | 7.55 ms | 200.90 ms |
| The same, widescreen | 3837×2160 | 140.7 | 6.94 ms | 7.22 ms | 7.38 ms | 214.85 ms |

As in Phase 8, the display paces every run at 144 Hz. The three layers (one 1024×1024 array of two pages) and a few
hundred more particles do not push a single frame past that. The slow single frames (max) are texture arrays loading
the first time they are used.

## Known gaps and decisions for later phases

- **The parallax layers are placeholders.** hdtool cuts the original background into three bands. A wall and a floor
  painted as one image cannot really be pulled apart, so in a strong shake the soft edges between bands show a slight
  double edge. Real layered art (from the artists, Phase 11) will not have that. The format and the renderer are
  ready for it.
- **Parallax only moves with the screen shake.** OMF arenas have no camera that pans. A slow drift of far layers (for
  example clouds in the Desert) would need art with layers that are meant to move. It is not done.
- **Ambience is hand-tuned and kept subtle.** It should not distract from the fight. Values may change after
  play-testing. That changes only the arena goldens.
- **The hazard glow is a generic glow per arena,** not drawn per hazard type. Real art may bring emissive maps for
  the hazard sprites, which the lighting of Phase 8 already supports.
- **The parallax test is a code and trace check, not a pixel check.** The playfield is never shifted by construction,
  and the unit test and traces check that. Comparing the robots' pixels with and without parallax would need the
  robots drawn without the background. The renderer cannot do that yet.

## How to run

```
openomf --force-renderer=OpenGL3-HD --hd-pack=<build>/hd-Release/atlas-2x --parallax=on --ambient=high
hdtool placeholder <resources> <pack dir> 2 --normals --parallax
hdtool pack <resources> <pack dir> <out dir>
ctest -C Release -R "hazard|shot-arena|tour" --output-on-failure
```
