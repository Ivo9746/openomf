# 21 — Phase 10 results: the modern HUD

Branch `hd/phase10-hud`, based on Phase 9 (`4c11e6e7`). Built and tested on Windows 11 with MSVC 14.44 (Debug and
Release) and Mesa 26.3.1 llvmpipe for the screenshot tests.

**No gameplay change.** The HUD is drawn from the render snapshot. The simulation never reads it. The state traces
and presentation events of all RECs are unchanged. The classic OpenGL3 renderer is unchanged: the HD HUD is a
feature of OpenGL3-HD.

**With HUD CLASSIC the picture is the Phase 9 picture,** with one exception: the announcements now stay out of the
arena light (see [Announcements](#announcements)). The screenshot runners select the classic HUD unless a test asks
for the HD one. All earlier golden images are still compared pixel for pixel; 11 of them changed, all because of the
announcements.

## Exit gate

| Requirement (Phase 10 plan) | Result |
|---|---|
| HUD values match the simulation every tick | `--hud-check` (all 70 `rec.*` and 69 `rollback.*` tests). Every tick, the HUD model is built from the snapshot twice: at the tick and halfway between it and the tick before. Each is compared with `game_state_hud_truth_of()`, which computes the HUD again from the robots and the arena with the classic formulas, independently of the snapshot. It compares visibility, both bars, flashing, names, score and the score texts, and requires the damage trail to be at least the bar. **0 mismatches in all RECs**, with and without rollbacks. A planted error (health 1% too low on one tick in 97) is found on the first such tick. |
| Bars show the exact last-tick value | The fill is the value of the last tick, also between ticks; only the damage trail and the flashing move in presentation time. Unit test and `--hud-check` (the halfway check). |
| No ghost damage after a rollback | The damage trail keeps the health of the last 96 ticks. A tick seen again after a rollback replaces the old one, and everything after it, so damage that the rollback took back drains away at once. Unit test. The trail also starts over on a new scene. |
| Goldens in 4:3 and 21:9 | `shot-hud.*`, 8 tests, 32 golden images in `rectests/screenshots-hud/`. See [Tests](#tests). |
| The setting changes the picture | Every `shot-hud` image must differ from the same image with the classic HUD (`screenshots-arena`, `screenshots`). |
| Earlier goldens and traces unchanged | Traces and presentation events: unchanged. Images: unchanged with HUD CLASSIC, except 11 lit images with an announcement in them. |
| Benchmark: 4K | RTX 3060 Ti, 2880×2160 HD layer, all effects on: classic HUD 138.4 FPS, HD HUD **140.8 FPS, 99th percentile 7.42 ms**, both the same. See [Benchmark](#benchmark). |
| Full suite Debug and Release | `ctest -E soak`: 301 of 301 in Release and in Debug: the 293 of Phase 9 plus the 8 `shot-hud` tests. `openomf_test_main`: 361 of 361. |
| CI on Windows and Linux | Commit `2ad991f4`: HD regression run 50051809989 passed on Windows and on Linux (gcc with warnings as errors). HD release run 50051809645 built the installer and ZIP and passed the install test. |

## What changed

| Item | Where | Notes |
|---|---|---|
| HUD in the snapshot | `render_snapshot.h`, `game_state.[ch]`, `score.[ch]`, `arena.[ch]` | Besides the bar values of Phase 4, the snapshot now has what the classic HUD prints: pilot and HAR name, score, the score texts that pop up (up to 8, with where they are and how far they have flown), the network ping and whether the UI is hidden. `chr_score_visible_texts()` gives the score texts the classic HUD draws, by the same rules; the classic score drawing now uses it too (pixel-identical). `game_state_hud_truth_of()` is the independent check. |
| HUD model and layout | new `game/presentation/hud_fx.[ch]` | `hud_model_build()`: what the HUD shows (fills, damage trail, flashing). `hud_fx_build()`: a list of rectangles and letters in 320×200 units with an anchor (left or right edge of the view). The layout is the classic one: bars, names, score and ping in the same places. |
| HD HUD layer | `gl3_hd_renderer.c`, new `shaders/hd_hud.vert`, `hd_hud.frag`, `video_hud.h`, `video.[ch]`, `renderer.h` | Drawn at screen resolution after lighting, bloom and the final pass, in the game's view without screen shake. Rectangles and letters are instanced quads, blended premultiplied. Bars have a frame, a gradient (top, middle, bottom colour) and a damage trail. |
| Letters | new `video/hud_font.[ch]` | A signed distance field made from the game's own small font (6×6), 8 texels per pixel, with an exact Euclidean distance transform. The letters keep the OMF shapes and stay sharp at any size, with an outline and a shadow. |
| Theme | `hd_pack.[ch]` | Optional `hud.tsv` in an HD pack. One line per colour role (frame, back, back_flash, health, endurance, trail, text, text_shadow): 1 to 3 colours (top, middle, bottom) as RRGGBB or RRGGBBAA. `outline` sets the letters' outline in thousandths of a font pixel. Without a theme, the HUD takes the classic HUD's colours from the live palette. Palette fades also dim a theme. A malformed file is logged and gives no theme. |
| Announcements | `arena.c` | See [Announcements](#announcements). |
| Settings and menu | `settings.[ch]`, `hd_pack.[ch]`, `menu_video.c` | **HUD** CLASSIC / HD (default **HD**), on the HD OPTIONS page after SMOOTH MOTION (the plan said HD EFFECTS; HUD is not an effect, and it fits there). Settings file: `[video] hud`. |
| Command line | `main.c`, `engine.[ch]` | `--hud=classic|hd` overrides the setting. `--hud-check` is for regression tests. |
| hdtool | `tools/hdtool/main.c` | `placeholder ... --hud` writes a test theme (green health, amber endurance) to `hud.tsv`. `validate` checks it and counts it as used. `pack` copies it to the compiled pack. |
| Tests | `testing/test_hud_fx.c`, `testing/test_hd_pack.c`, `RecTests.cmake`, `RunRecTest.cmake`, `RunScreenshotTest.cmake`, `RunSceneTour.cmake` | See [Tests](#tests). |

## How the HUD works

- **Bars.** The fill is exactly the classic value of the last tick: health / max health, and for endurance the part
  left (empty while a robot is stunned, as in the classic bar). Between ticks it does not move.
- **Damage trail.** Behind the health fill, a light bar shows the health of a moment ago. It holds for 18 ticks after
  the hit, then drains at 2% of the bar per tick. It is a function of the past ticks' health and the display time
  only, so it looks the same at any frame rate.
- **Flashing.** As in the classic HUD, the endurance bar flashes below 50%, every 10 ticks, counted in game ticks.
- **Widescreen.** The left HUD is anchored to the left edge of the view and the right HUD to the right edge, so in
  16:9 and 21:9 it sits in the corners, not over the playfield.
- **No shake.** The HUD does not move with the screen shake.
- **Pause menu.** While the pause menu is open, the HD HUD is not drawn. The menu is part of the classic picture, and
  the HUD layer would cover it.
- **Menus** stay classic. Round tokens and pilot portraits stay sprites, as in Phase 5.

## Announcements

READY, ROUND and its number, FIGHT, YOU WIN and YOU LOSE are drawn as sprites, as before. Until now they were lit by
the arena light like the robots, and in a dark arena they were dimmed. They are now marked as HUD
(`hud_anchor`, presentation only, not part of the state hash). Like the round tokens and portraits, they are
therefore not lit (the material pass marks them unlit, as all HUD sprites) and not clipped to the playfield in
widescreen. Parallax moves only background layers, so it never moved them. With lighting off, nothing changes.

This changed 11 earlier golden images: PYROS_DESTRUCT (YOU WIN) in `screenshots-arena` and `screenshots-light`, and
FIGHT in five arena images of the lit `tour.scenes` run. Each difference was checked: only the announcement and its
glow changed.

## Tests

| Test | What it checks |
|---|---|
| `rec.*`, `rollback.*` (139) | Now also run with `--hud-check`: 0 mismatches, and the REC must have ticks with a HUD. |
| `shot-hud.<REC>` (5) | The `shot-arena` setup plus `--hud=hd`, with the 2× placeholder pack and its test theme: golden images, an unchanged trace, and different from the `shot-arena` images. |
| `shot-hud.POWERPLANT-WALL-SPLAT-wide` | The same in a 16:9 view. |
| `shot-hud.AIR-HIT-original` | Original+ (no pack) with the HD HUD in the palette's colours, 4:3; must differ from the Original images. |
| `shot-hud.AIR-HIT-21x9` | The same in a 21:9 window (840×360). |
| `hdtool.placeholder-2x`, `validate-2x`, `pack-all` | The 2× placeholder pack now has a HUD theme. It is validated and packed. |
| Unit tests (8) | `test_hud_fx.c`: the bars show the last tick, between ticks too; the damage trail holds, drains and is never below the bar; a rollback takes back the trail; the layout (anchors, classic places, right-aligned texts); the texts; the font's distance field (inside, outside, symmetric, edge at 0.5). `test_hd_pack.c`: parsing `hud.tsv`, malformed lines; the HUD setting. |
| All earlier screenshot tests | With the classic HUD. |

## Benchmark

`--benchmark` as in Phase 9: PYROS_DESTRUCT (Stadium) at normal speed, Release, RTX 3060 Ti, 2560×1440 display at
144 Hz, a 1600×900 window, 2× pack, `--hd-render-height=2160`, all effects on (particles, smooth shake, lighting, soft
shadows, bloom HIGH, parallax, ambience HIGH).

| HUD | HD layer | FPS | median | 95% | 99% | max |
|---|---|---|---|---|---|---|
| Classic | 2880×2160 | 138.4 | 6.94 ms | 7.19 ms | 7.42 ms | 354.39 ms |
| HD | 2880×2160 | 140.8 | 6.94 ms | 7.16 ms | 7.42 ms | 209.35 ms |
| HD, widescreen | 3837×2160 | 141.3 | 6.94 ms | 7.20 ms | 7.49 ms | 177.96 ms |

The display paces every run at 144 Hz. The HUD is a few hundred quads and one 1024×896 texture. The slow single frames
(max) are texture arrays loading the first time they are used.

## Known gaps and decisions for later phases

- **The theme is a placeholder.** The test theme only shows that a pack can restyle the HUD. A real theme, and
  perhaps a HUD font drawn for HD, comes with the art (Phase 11).
- **Round tokens, portraits and announcements stay sprites.** They are part of the game's sprites, and HD art for
  them can come in a pack like any other sprite.
- **The pause menu and other menus stay classic.** A reskin of the menus is not part of this phase.
- **The HUD check covers what the HUD shows, not how it is drawn.** The golden images cover the drawing.

## How to run

```
openomf --force-renderer=OpenGL3-HD --hd-pack=<build>/hd-Release/atlas-2x --hud=hd
openomf --hud=classic
hdtool placeholder <resources> <pack dir> 2 --normals --parallax --hud
ctest -C Release -R "shot-hud|rec\.|rollback\." --output-on-failure
```
