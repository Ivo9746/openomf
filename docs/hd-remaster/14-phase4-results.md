# 14 — Phase 4 results: HD renderer skeleton

Branch `hd/phase4-hd-renderer`, based on the Phase 3 branch (`52c9c24d`). Built and tested on Windows 11 with
MSVC 14.44 (Debug and Release), Mesa 26.3.1 llvmpipe for the screenshot tests, and an NVIDIA RTX 3060 Ti for the
benchmark.

**No gameplay change.** The new renderer is a second renderer plugin next to the classic one. The classic OpenGL3
renderer stays the default and is unchanged. All goldens from Phase 0–3 are unchanged.

## Exit gate

| Requirement (doc 09) | Result |
|---|---|
| Every scene renders in HD mode with the placeholder pack | `tour.scenes`: all 17 scenes of the scene tour render through OpenGL3-HD with the 2× placeholder pack of every game file. Each one matches its HD golden image, and texture arrays from 13 files are loaded on the way. |
| Original mode still pixel-identical | `shot.*` (12 RECs, 4 ticks each) unchanged against the Phase 0 goldens. In addition, `shot-plus.*` runs the same 12 RECs through OpenGL3-HD **without** a pack (Original+), and `tour.scenes` compares all 17 scenes of Original+ with Original: all identical. |
| 4K at 60 Hz in the benchmark scene | PYROS_DESTRUCT at normal speed with the full pack and a 3840×2160 HD layer: **141.9 FPS, 99th percentile frame time 7.17 ms**, the same as the classic renderer. See [Benchmark](#benchmark). |
| REC/hash suite unchanged | `ctest -E soak`: 176 of 176 tests pass in Debug and in Release. That covers the unit tests (313 tests, 8,152 asserts), 70 REC trace tests, 69 more with the Phase 2 pack, 27 screenshot tests and 11 HD tests. |

## What changed

| Item | Where | Notes |
|---|---|---|
| HD pack loader | `video/hd_pack.[ch]` | Reads a pack compiled by `hdtool pack`: `atlas.tsv` and the KTX2 texture arrays (doc 13). The parser is strict: any malformed line rejects the pack, and the game then runs as Original+. |
| Renderer `OpenGL3-HD` | `video/renderers/opengl3/gl3_hd_renderer.[ch]` | Registered after the classic renderer, so it is never picked by default. It shares the classic helpers: atlas, object array, shaders, FBOs. |
| Shaders | `shaders/hd_plain.frag`, `hd_sprite.vert/.frag`, `hd_post.vert/.frag` | Described [below](#how-a-frame-is-drawn). |
| Small hooks | `object_array_bind()`, `vga_state_get_base_palette()` | Both read-only. The renderer needs the base palette for pilot colours. |
| Settings | `settings.[ch]`, `menu_video.c` | `[video] hd_art` (default on) and `hd_pack` (folder, default `<resources>/hd`). Video menu: "HD ART" OFF/ON switches at runtime. |
| Command line | `main.c`, `engine.[ch]` | `--hd-pack <dir>`, `--hd-render-height <1..8640>`, `--benchmark`, `--scene-tour <ticks>` |
| hdtool | `tools/hdtool/main.c` | Placeholder albedo is now `shade × 17` (was `48 + shade × 13`), so a colormasked shade maps to the full ramp. `hdtool pack` without file names packs every file. |
| Tests | `testing/test_hd_pack.c`, `cmake-scripts/RecTests.cmake`, `RunScreenshotTest.cmake`, `RunSceneTour.cmake` | Described [below](#tests). |

## Modes

The roadmap names three modes. They come from the renderer choice (Video menu → RENDERER) and the HD ART switch:

| Mode | Renderer | HD ART | What is drawn |
|---|---|---|---|
| Original | OpenGL3 | – | The classic renderer, unchanged |
| Original+ | OpenGL3-HD | OFF, or no pack found | The HD renderer's pipeline with no HD art. Pixel-identical to Original (tested), at the cost of one extra full-screen pass. It is the base for the later phases (widescreen, effects), which add to it without HD art. |
| HD | OpenGL3-HD | ON and a valid pack | HD art wherever the pack has the frame. Every other frame is drawn as in Original. |

Switching HD ART calls `video_reinit_renderer()`, which re-opens the pack without restarting the video system.
Switching renderer restarts the video system, as it already did.

## How a frame is drawn

1. **Classic pass.** The whole frame is drawn exactly as the classic renderer draws it, into its paletted 320×200
   framebuffer. It is then resolved twice:
   - into the **classic** image, through the live palette (`rgba.frag`);
   - into the **plain** image, the same indices through the live palette but without remaps (`hd_plain.frag`).
     The plain image is what each pixel would look like without shadows, translucency and other effects.
2. **HD layer.** The HD layer is drawn at viewport resolution, or at `--hd-render-height`. Sprites are drawn in the
   game's draw order, one instanced quad each, in runs per texture file. Blending is dual-source:
   `glBlendFunc(GL_ONE, GL_SRC1_COLOR)`, with premultiplied colour and a per-channel coverage factor.
   - **Sprite with HD art:** the premultiplied art. Pilot colours come from the colormask: the mask selects a
     colour range, and the shade is looked up in the palette at `pal_offset + 16·range + shade`.
     Palette effects (HAR flashes, fades) reach pilot colours through the live palette, and other colours as a
     transfer from base to live palette at the original pixel nearby that is most like the art (changed later, see
     [23](23-automatic-art.md)).
   - **Sprite without HD art:** writes a hole (alpha 0) over exactly the 320×200 pixels the original sprite covers,
     including the transparency noise of fading objects.
   - **Effect draws** (shadows, additive glow, translucency, remapped draws) add nothing to the HD layer. They stay
     in the classic image only.
3. **Composite** (`hd_post.frag`). Where the HD layer is empty, the classic pixel is copied exactly. That is why
   Original+ and the frames without art are pixel-identical. Elsewhere the HD colour is laid over the plain image.
   The difference between classic and plain is then applied to the result: darker pixels as a ratio, brighter ones
   as a lift towards white, per channel. That gives the HD art the classic shadows, translucency, glow and
   flash/fade.

HD art is found by the fingerprint of the sprite's original pixels (doc 13), cached per surface. When several pack
entries have the same fingerprint (the same image in MELEE and in a HAR file), the renderer prefers a texture that
is already loaded. Surfaces made at runtime have pixels above 255 or no frame key, and are drawn as originals.

Texture arrays are loaded the first time a frame from that file is drawn, and freed after 600 frames without use.

## Tests

| Test | Label | What it checks |
|---|---|---|
| Unit suite "HD packs" (4 tests) | – | Index parsing, the same-fingerprint chain, rejected malformed lines, KTX2 header checks, configuration |
| `hdtool.placeholder-2x`, `hdtool.pack-all` | `hd` | Fixture: a 2× placeholder pack of all 30 game files (5,141 frames, about 1.6 GB of texture arrays in `<build>/hd-<config>/atlas-2x`) |
| `shot-plus.<NAME>` (12) | `shot` | OpenGL3-HD without a pack against the classic goldens of `shot.<NAME>`, plus an unchanged state trace |
| `shot-hd.PYROS_DESTRUCT`, `shot-hd.STASIS-FREEZES` | `shot;hd` | OpenGL3-HD with the 2× pack against `rectests/screenshots-hd/`. Covers both players' colormasks, fire, shadows, and Chronos' stasis (a remapped HAR). The state trace must also be unchanged. |
| `tour.scenes` | `shot;hd` | The scene tour three times: Original, Original+ (must equal Original), HD (at least 10 arrays loaded, each scene equal to `rectests/screenshots-hd/tour/`) |

Set `OMF_UPDATE_GOLDENS=1` to rewrite the HD goldens after an intended change.

**Scene tour.** `--scene-tour <ticks>` visits INTRO, MENU, CREDITS, MECHLAB, VS, MELEE, NEWSROOM, ARENA0–4,
SCOREBOARD, END, END1 and END2, and captures each one after a fixed number of ticks. SCENE_TRN_CUTSCENE is left
out because it fails outside a tournament, and LOBBY because it needs a network. The first version captured arenas
after static ticks and ran the ticks against the wall clock. Its arena captures then differed between two runs of
the same renderer (AI and timing). It now runs exactly one static and one dynamic tick per frame, and captures
arenas after dynamic ticks. The tour then gave the same images in every run: two runs of the test and a repeat of
99 tests under load (`--repeat until-fail:2`, 8 in parallel).

## Benchmark

`--benchmark` logs the time between finished frames after 60 warm-up frames. Run: PYROS_DESTRUCT played at normal
speed (`--play`), Release, RTX 3060 Ti, 2560×1440 display at 144 Hz, windowed, full 2× pack.

| Mode | Window | HD layer | FPS | median | 95% | 99% | max |
|---|---|---|---|---|---|---|---|
| Original | 1600×1200 | – | 144.0 | 6.94 ms | 7.04 ms | 7.12 ms | 10.95 ms |
| HD | 1600×1200 | 1600×1200 | 140.7 | 6.95 ms | 7.06 ms | 7.15 ms | 211.45 ms |
| HD | 1600×1200 | 2880×2160 (4:3 at 2160p) | 141.9 | 6.95 ms | 7.07 ms | 7.17 ms | 144.26 ms |
| HD | 1600×900 | 3840×2160 (16:9 stretched) | 141.9 | 6.95 ms | 7.06 ms | 7.17 ms | 144.46 ms |

The display paces every mode at 144 Hz (vsync and the frame limit are off; the Windows compositor paces the window). The HD layer at 4K does not push a single frame past that, so 60 Hz has
wide margin. The pure GPU time is hidden by this pacing and was not measured separately. The window's own composite
pass still ran at window size, not at full 4K. The single slow frames (max) are texture arrays loading the first
time they are used: up to 4096×4096×N RGBA8 with mipmaps, read and uploaded on the render thread.

## Known gaps and decisions for later phases

- **BK backgrounds, HUD and fonts are not in the pack.** `hdtool` (Phase 3) lists sprite frames only. The arena
  backgrounds, the HUD bars, portraits and text therefore stay classic in HD mode. Next step: give background
  images and fonts a frame key and an entry in the pack.
- **Texture loads hitch** (up to about 200 ms the first time a file is used). Load the arrays of a scene while
  it is being set up, or on a worker thread.
- **No scaler or CRT shader in OpenGL3-HD.** The composite replaces the classic scaler pass. The renderer has no
  scaler choice yet.
- **The composite works in sRGB values, not linear light.** This is chosen so that Original+ is exact. Phase 8
  (lighting, bloom) will need linear blending for the HD layer.
- **Mipmaps up to level 1**, as `hdtool pack` writes them. Enough for 2× and 4× art down to 1080p; more levels
  belong in the packer.
- **Effects in HD mode are the classic ones**, applied to the HD art through the composite: shadows, glow,
  translucency, flash, fade, remaps. The shader versions of the roadmap's effect list are therefore the transfer
  in `hd_post.frag`. Dedicated HD effects come in Phases 7–8.
- **The one MELEE frame with player 2 colours at indices 48–95** (doc 13) is not handled specially yet: the
  colormask covers 0–47 only, and the frame was not checked by eye. The real pack needs a second mask range or the original
  palette path for that frame.

## How to run

```
openomf --force-renderer=OpenGL3-HD --hd-pack=<build>/hd-Release/atlas-2x
openomf --force-renderer=OpenGL3-HD --hd-pack=<pack> --hd-render-height=2160 --benchmark --play rectests/PYROS_DESTRUCT.REC
ctest -C Release -L hd --output-on-failure
```

Without `--hd-pack`, the pack is read from `hd_pack` in the settings, or else from `<resources>/hd`.
