# 22 — Phase 11 results: the art pipeline, per asset

Branch `hd/phase11-art`, based on Phase 10 (`4eb3f1ee`). Built and tested on Windows 11 with MSVC 14.44 (Debug and
Release) and Mesa 26.3.1 llvmpipe for the screenshot tests.

**No gameplay change, no change to the picture.** Phase 11 adds tools around the art: a kit for artists, a check per
asset, an in-game viewer and packing per asset. The simulation, the state traces, the presentation events and every
earlier golden image are unchanged.

**There is no real art yet.** Phase 11 is the pipeline that real art goes through. It is proven with Jaguar
(FIGHTR0) and a *pretend* delivery made by `hdtool mock`: the originals scaled up and tinted green, then broken on
purpose in five ways. Where the real art comes from is still open (see [Open decisions](#open-decisions)).

## Exit gate

| Requirement (Phase 11 plan) | Result |
|---|---|
| A kit per asset for artists | `hdtool kit <resources> FIGHTR0 <dir> [scale]`: 258 images to draw (306 frames, 229 with a colormask), each with a reference, a guide layer and a mask template, 43 onion-skin sheets, `images.tsv` and `README.txt`. 4.2 s. See [The kit](#the-kit). |
| Validator per asset: coverage, silhouette, anchors | `hdtool validate ... --asset FIGHTR0` checks only that file's frames and ends with one verdict: **PASS**, **PASS with warnings**, **IN PROGRESS (x of y)** or **FAIL**. New: the anchor check (art drawn ≥ 1 original pixel off its anchor is an error, ½ pixel a warning) and the normal map check. See [The check per asset](#the-check-per-asset). |
| No false findings on good art | The 2× and 4× placeholder packs of every file (5141 frames): 0 errors, 0 warnings. |
| Every kind of broken art is caught | Five broken deliveries (shifted, wrong size, missing colormask, broken normal map, orphan file): each FAILS with its own message. `hdtool.art-pilot`. |
| In-game viewer | `--viewer=FIGHTR0` and **F7** in the game: every animation and frame, played or stepped, original and HD side by side, the original's outline, anchor, hit points, the silhouette difference, pilot colours, lighting with a light that follows the mouse, reloading the pack with one key. See [The viewer](#the-viewer). |
| Pack one asset into an existing pack | `hdtool pack ... --partial --update FIGHTR0`: the 40 delivered images replace FIGHTR0's 306 frames in a copy of the full 2× pack; the art of every other file (4835 frames) is kept line for line. Frames without art show the original in the game. |
| Pilot: one HAR end to end | Jaguar: kit → delivery → check → pack → viewer and game. See [Pilot: Jaguar](#pilot-jaguar). |
| Full suite Debug and Release | `ctest -E soak`: 306 of 306 in Release and in Debug: the 301 of Phase 10, `hdtool.art-pilot` and 4 `shot-viewer` tests. `openomf_test_main`: 366 of 366. |
| CI on Windows and Linux | Commit `c63643e0`: HD regression run 50150174348 passed on Windows and on Linux (gcc with warnings as errors). The first run, 50129492132 on `994dcb5c`, passed on Windows but did not build on Linux: gcc warned that the viewer could cut off a long file name. `c63643e0` refuses such a name instead. No HD release run was started for this branch. |

## What changed

| Item | Where | Notes |
|---|---|---|
| Art checks | new `resources/hd_art_check.[ch]` | Pure functions shared by hdtool, the viewer and the unit tests: which original pixels the art covers (a pixel is covered when at least half of its block of art texels has alpha ≥ 128), the silhouette difference, the anchor search and the normal map check. See [How the anchor check works](#how-the-anchor-check-works). |
| hdtool | `tools/hdtool/main.c` | New `kit` and `mock`. `validate` has `--asset`, the anchor and normal map checks and a verdict. `pack` has `--partial` (leave out frames without art) and `--update` (repack only the files named, keep the rest of the compiled pack). |
| Viewer | new `game/art_viewer.[ch]`; `engine.[ch]`, `main.c` | `--viewer=<spec>`, `--viewer-art=<source pack>`, `--viewer-shot=<file>` (tests); F7 in the game. Needs OpenGL3-HD. |
| Draw an original although the pack has art | `video/enums.h`, `gl3_hd_renderer.c`, `gl3_renderer.c` | New sprite option `SPRITE_NO_HD`, for the viewer's "original" side. The classic renderer ignores it. |
| HUD items in any colour | `video_hud.h`, `gl3_hd_renderer.c`, `hud_fx.c` | `VIDEO_HUD_CUSTOM` with an RGBA colour: the viewer draws its marks and texts on the HUD layer, at screen resolution. The HUD of the game does not use it. |
| PNG | `utils/png_reader.[ch]` | `read_rgba_png()`: any PNG as straight RGBA, for the viewer's checks. |
| Tests | `testing/test_hd_art_check.c`, `RecTests.cmake`, new `RunArtPilotTest.cmake`, `RunViewerShotTest.cmake` | See [Tests](#tests). |

## Art guide for artists

This is the part to hand to an artist. `README.txt` in every kit says the same in short.

### What you draw

One image per entry in the kit's `images.tsv`. Frames that show the same picture share one image, so Jaguar has 258
images for 306 frames. The names are the pack's names:

- `af/FIGHTR0/move12/sprite4`: an image only that frame uses;
- `by-fingerprint/<16 hex digits>`: an image several frames use (in this file or in others).

Each line of `images.tsv` gives the art size, the original size, the anchor in art pixels from the top left (it may lie
outside the image: a HAR's anchor is at its feet), whether the image needs a colormask, how many frames show it, one
of those frames, and a status column (`todo`) for your own bookkeeping.

### The kit

| Folder | What it is |
|---|---|
| `reference/<name>.png` | The original, scaled up without smoothing, in the colours the game shows. Draw over it. |
| `guide/<name>.png` | A transparent layer to put over your drawing: the original's outline (cyan) and the anchor (red cross, when it is inside the image). |
| `mask-template/<name>.mask.png` | For images with pilot colours: which parts take the pilot's primary (red), secondary (green) and tertiary (blue) colour, taken from the original. |
| `sheets/move<N>.png`, `anim<N>.png` | Each animation, frame by frame, with the previous frame faintly behind it: how the motion flows. |

The scale is the kit's last argument (1 to 8, default 4). A pack has one scale (`pack.ini`); 4 is a good choice for
4K screens.

### What you deliver

A folder (the HD pack's source) with `pack.ini` containing `scale = <scale>`, and per image, under the same names:

| File | Required | Format |
|---|---|---|
| `<name>.png` | yes | RGBA, straight (not premultiplied) alpha, sRGB, **exactly** the size in `images.tsv`. |
| `<name>.mask.png` | where `images.tsv` says `yes` | Same size. R, G, B = how much of the pilot's primary, secondary, tertiary colour; alpha = coverage. Draw those parts of the art in grey shades: the game tints them. |
| `<name>.normal.png` | no | Same size. RGB = normal × 0.5 + 0.5, blue towards the viewer (flat = 128, 128, 255). Used by the arena light (Phase 8). |
| `<name>.emissive.png` | no | Same size. What glows, in its own colour. |
| `<name>.ini` | no | `bleed_left`, `bleed_top`, `bleed_right`, `bleed_bottom`: original pixels the art may reach beyond the original image, for glows and soft edges. The art grows by bleed × scale on each side. |

### Rules that keep the game the same

1. **Keep the silhouette.** Collisions use the original image, never the art. If the art is bigger or smaller than the
   original, a hit lands where nothing is drawn, or something drawn cannot be hit. The validator warns when more than
   15% of the original's pixels differ.
2. **Keep the anchor.** The game places the original by its anchor; the art is put in exactly the same place. Art
   drawn one pixel to the side looks like jitter between frames. The validator finds such shifts (see below).
3. **Keep the timing.** You draw the frames the game has, no more and no fewer: the animation timing is part of the
   game and stays.
4. Effects such as glows go into the bleed, not into the silhouette.

### The loop

```
hdtool kit      <resources> FIGHTR0 kit 4
  ... draw ...
hdtool validate <resources> <source pack> report.txt --asset FIGHTR0
hdtool pack     <resources> <source pack> <compiled pack> --partial --update FIGHTR0
openomf --force-renderer=OpenGL3-HD --hd-pack=<compiled pack> --viewer=FIGHTR0 --viewer-art=<source pack>
```

In the viewer, change art, run `pack` again and press **R**: the viewer reloads the pack.

## The check per asset

`hdtool validate <resources> <source pack> [report.txt] --asset <file>` checks only the frames of that game file
(e.g. `FIGHTR0`, `ARENA0`), its parallax layers when it is a scene, and orphan files under `af/<file>` and
`bk/<file>`. Without `--asset` it checks the whole pack as before.

Per image: the size (with bleed), that the colormask exists where pilot colours are used and has the same size, that
every lighting map can be read and has the same size, the silhouette difference, the anchor, and the normal map.

The last line is the verdict:

| Verdict | Meaning | Exit code |
|---|---|---|
| `PASS` | Every frame has art, no errors, no warnings, no orphans. | 0 |
| `PASS, N warnings to review in the viewer` | Every frame has art and no errors; look at the warnings in the viewer. | 0 |
| `IN PROGRESS (x of y frames covered)` | No errors so far, but not every frame has art yet. | 1 |
| `FAIL (errors, orphans)` | Something is wrong; the report lists it. | 1 |

### How the anchor check works

The art should cover the original in place. The check compares which original pixels the art covers with the
original's pixels at every shift up to 3 original pixels in each direction, first in whole pixels, then refined by
half pixels. The shift is **clear** when the best shift has much less mismatch than no shift at all: under 75% of it
for half a pixel, under 80% otherwise. A clear shift of one original pixel or more is an error, half a pixel a warning:
"is drawn +1.0, +0.0 original pixels off its anchor".

Art whose silhouette is different on purpose (a cape that reaches beyond the outline) has no clear best shift. It
gives the silhouette warning, not an anchor error.

### Normal maps

A texel is broken when its length is outside 0.75 to 1.25, or when it faces away from the viewer (z < −0.05). Only
texels where the art is opaque count. More than 2% broken texels is an error.

## The viewer

```
openomf --force-renderer=OpenGL3-HD --hd-pack=<compiled pack> --viewer=FIGHTR0 [--viewer-art=<source pack>]
```

or **F7** in the game: the HAR of player 1 in a fight, otherwise the scene shown. The game stands still while the
viewer is open. Not in a network game. F6 was already the debug view, so the plan's "F6" became F7.

The spec is `<file>[,move=N][,frame=N][,mode=split|hd|classic][,marks=oahd][,pilot=N][,light=off|on|point][,lightpos=XxY]`.
`<file>` is a HAR (`FIGHTR0` to `FIGHTR10`) or a scene (`ARENA0`, `MECHLAB`, ...); for a scene, `move` is the
animation number.

| Key | What it does |
|---|---|
| ← → | previous / next frame |
| ↑ ↓ | previous / next animation (move) |
| Space | play the animation with its own timing (the animation script), or stop |
| Tab | view: original and HD side by side, HD only, original only |
| O | the original's outline (cyan) |
| A | the anchor (red cross) |
| H | the hit points of the frame (yellow), from the AF file |
| D | the silhouette difference: red where the art leaves the original uncovered, yellow where it covers more (needs `--viewer-art`) |
| P | the next of 6 sets of pilot colours, to see the colormasks |
| L | lighting: off, the arena light (ambient and key light, shapes normal maps), and a point light that follows the mouse |
| R | reload the compiled pack and the source art |
| Esc | close the viewer (back to the game when opened with F7) |

The top lines name the frame (`af/FIGHTR0/move1/sprite0`), its fingerprint and whether the compiled pack has art for
it. With `--viewer-art` they also give the check of the source art: its silhouette difference and anchor, or why it
cannot be checked (none, or the wrong size).

HARs stand at their anchor on a line; scene sprites are drawn at the animation's start position.

## Pilot: Jaguar

`hdtool mock <resources> FIGHTR0 <dir> 2 [--images N] [--defect shift|size|mask|normal|orphan]` makes a pretend
delivery: the originals scaled up, tinted green so that they cannot be confused with the placeholders, a flat normal
map and the colormasks. A defect breaks the first image (`af/FIGHTR0/move1/sprite0`) in one way.

| Step | Result |
|---|---|
| Kit at 2× | 258 images, 306 frames, 229 colormasks, 43 sheets. |
| Delivery of the first 40 images | `IN PROGRESS (40 of 306 frames covered)`, 0 errors. |
| Delivery of all 258 images | `PASS`, exit code 0. |
| Shifted 1 pixel to the right | `error: ... is drawn +1.0, +0.0 original pixels off its anchor`, and an 18% silhouette warning. FAIL. |
| One original pixel too wide | `error: ... is 90x166, expected 88x166`. FAIL. |
| Colormask missing | `error: ... .mask.png is missing (the image is drawn with pilot colours)`. FAIL. |
| Normal map facing away | `error: ... .normal.png: 5820 of 5820 texels are not normals ...`. FAIL. |
| A file no frame uses | `orphan: af/FIGHTR0/move1/sprite999.png`. FAIL. |
| `pack --partial --update FIGHTR0` (the shifted delivery) into a copy of the full 2× pack | FIGHTR0: 40 images on one 1024×1024 page; 306 → 40 FIGHTR0 lines in `atlas.tsv`; the other 4835 lines unchanged. |
| Viewer | The delivered frames show the green art; the anchor line says "ANCHOR OFF BY +1.0, +0.0 PIXELS"; the difference marks show red on the left edges and yellow on the right. Frames without art show the original. |

### The gate per asset

An asset (one game file) is done when:

| | Gate | How |
|---|---|---|
| 1 | Every frame has art | `validate --asset`: no `missing` lines |
| 2 | No errors, no orphans | `validate --asset`: verdict `PASS` or `PASS, N warnings` |
| 3 | Every warning reviewed | the viewer, with `--viewer-art` and mark D, at the frames the report names |
| 4 | Looks right in motion, in pilot colours and in the light | the viewer: Space, P, L |
| 5 | Looks right in a fight | the game with the compiled pack, F7 to step through a frame that looks wrong |
| 6 | Nothing else changed | `ctest -E soak` with the compiled pack: traces and goldens unchanged |

## Tests

| Test | What it checks |
|---|---|
| `hdtool.art-pilot` | `RunArtPilotTest.cmake`: the kit (count and files), a partial and a full delivery, the five broken deliveries with their messages and FAIL, and `pack --partial --update` into a copy of `atlas-2x` (40 FIGHTR0 frames, every other line of `atlas.tsv` unchanged). |
| `shot-viewer.FIGHTR0-split` | The viewer: original and HD side by side, all marks, against the placeholder pack. Golden image. |
| `shot-viewer.FIGHTR0-lit` | HD only, a point light, other pilot colours. |
| `shot-viewer.ARENA0-scene` | A scene sprite ("YOU LOSE") at its start position. |
| `shot-viewer.FIGHTR0-pilot` | The pilot's shifted delivery: the anchor line and the difference marks. |
| Unit tests (5) | `test_hd_art_check.c`: the same silhouette at scales 1 to 6 and with bleed gives no difference and no shift; shifts of a whole and half pixel in each direction are found exactly; art beyond the outline is not taken for a shift; coverage; normal maps. |
| `hdtool.validate`, `validate-2x` | The full placeholder packs, now with the anchor and normal checks: still 0 errors and 0 warnings. |
| All earlier tests | Unchanged. |

Each `shot-viewer` test draws another animation first, so that anything left of an earlier frame shows in the
screenshot.

The viewer's keys are not covered by the automated tests. They were checked afterwards with key messages sent to the
game's window: every key in the table above, and F7 eight times in a row in four runs of a REC fight. That found two
faults, both fixed:

- **Earlier frames stayed on the screen**, and after F7 the fight did too. The renderer does not clear the frame
  before, because the game's backgrounds always cover it. The viewer now draws a black background first. The golden
  images did not change; with the new order of drawing, all four tests fail without the fix.
- **Closing the viewer with Esc could pause the fight.** The viewer closed when Esc was pressed, and the game then saw
  the key still held. It now closes when Esc is released. The state hashes were right in both cases; with the fix the
  tick counter of the trace is too.

The viewer also empties the renderer's sprite cache when it opens and closes, as a scene change does, so that opening it
often in one fight cannot fill the cache.

## Open decisions

- **Where the art comes from.** (a) Your own or hired artists, with the kit above; (b) a better automatic upscaler,
  which can be written as an hdtool command and goes through the same check; (c) AI-generated art, not advised. Before
  any HD art is distributed in public, the rights to art derived from the OMF originals have to be checked.
- **BC7 compression.** The compiled pack is RGBA8: Jaguar at 2× with colormasks and normal maps is 31.6 MB, at 4× four
  times that. BC7 would make it 4 times smaller (8 MB at 2×), but needs an encoder library: a new dependency, so it
  waits for approval and for real art.

## How to run

```
hdtool kit      <resources> FIGHTR0 kit 4
hdtool mock     <resources> FIGHTR0 delivery 2 --images 40 [--defect shift]
hdtool validate <resources> delivery report.txt --asset FIGHTR0
hdtool pack     <resources> delivery <compiled pack> --partial --update FIGHTR0
openomf --force-renderer=OpenGL3-HD --hd-pack=<compiled pack> --viewer=FIGHTR0,move=1 --viewer-art=delivery
ctest -C Release -R "art-pilot|shot-viewer" --output-on-failure
```
