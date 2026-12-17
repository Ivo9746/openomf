# 13 — Phase 3 results: frame identity, HD pack format, tooling, texture budget

Branch `hd/phase3-frame-identity`, based on the Phase 2 branch (`9897519b`).
Built and tested on Windows 11 with MSVC 14.44, as in the earlier phases.

**No gameplay or visual change.** The game only gains a frame key on every sprite; nothing reads it yet (the HD
renderer of Phase 4 will). All goldens from Phase 0–2 are unchanged.

## Exit gate

| Requirement (doc 09) | Result |
|---|---|
| 100% frame coverage report for the placeholder pack | `hdtool validate`: **5,141 of 5,141 frames covered**, 0 errors, 0 warnings, 0 orphans (test `hdtool.validate`) |
| Frame inventory known | **5,141 frames with an image, 3,124 distinct images** in 19 scene files and 11 HAR files (test `hdtool.inventory`) |
| Texture budget known | See [Texture budget](#texture-budget): about 20.3 million original texels; at 4× 509 MB in BC7, 2,036 MB uncompressed |

## What changed

| Item | Where | Notes |
|---|---|---|
| Frame key on every sprite | `resources/frame_key.[ch]`, `resources/sprite.[ch]`, `resources/animation.c` | `sprite.key`: source (AF/BK), file stem, move/animation, frame number and the fingerprint of the original image. Set in `animation_create()` for every frame loaded from game data, also for frames that reuse another frame's image ("missing" sprites, which get their own path key and the image's fingerprint). Copies and references keep the key. Sprites made at runtime have no key. |
| Fingerprint | `frame_fingerprint()` | FNV-1a 64 over width, height, transparent index (little-endian u32 each) and the palette indices, one byte per pixel; 16 hex digits. Reference values are pinned in a unit test, so a change is caught. Equal for both pixel types (`USE_EXTENDED_PALETTE`). |
| Scale2x | `utils/scale2x.[ch]` | Pixel-art 2× upscaler for indexed images (no new colours, no new transparency); applied twice for 4×. |
| `hdtool` | `tools/hdtool/` | Inventory, export, placeholder pack, validator, packer, key check (below). |
| Tests | `testing/test_frame_key.c`, `cmake-scripts/RecTests.cmake` | 5 unit tests; 6 CTest tests with label `hd`. |

The Phase 2 test pack (`tools/hdplaceholder`, `rec-hd.*`) is unchanged: it tests the mod path with the existing mod
format.

## Frame identity

Every frame has two names (doc 06 §5.2):

```
path key:     af/FIGHTR2/move12/sprite4    bk/ARENA0/anim5/sprite0
fingerprint:  8145070a150a1a52             (of the decoded original image)
```

An HD image is looked up **by fingerprint first, then by path key**. Images that appear in several places are
therefore drawn once: of the 5,141 frames, 2,017 show an image that appears earlier as well. The reuse also crosses
files: the HAR images in MELEE are the HARs' own frames, and explosions appear in a HAR file and an arena file.

`hdtool check-keys` loads every file with the game's own loaders (`af_create()`, and for scenes the
`bk_info_create()` calls of `bk_create()`) and compares the key each sprite gets with the inventory: same frames,
same fingerprints, sizes and origins (5,141 of 5,141, test `hdtool.check-keys`). It found that the game moves the
origin of move 1 (jumping) of every HAR 60 pixels up after loading; the inventory now records that origin.

## Pilot colours (colormask)

Palette indices 0–47 hold three ranges of 16 shades. They show the pilot's colours:

- in every HAR sprite (player 2's HAR is drawn with an offset of 48, so the same 0–47 in the image);
- in the scene sprites of the arenas, MECHLAB, MELEE, NEWSROOM and VS, which load the pilots' colours into the
  palette.

In the other scenes (INTRO, END, CREDITS, tournament scenes) indices 0–47 are ordinary colours. The inventory marks
each frame (`pilot_colors`), and an image needs a colormask when any frame that shows it is drawn with pilot colours.
No image is used both ways. One MELEE frame also uses indices 48–95, which hold player 2's colours there; the
colormask covers only 0–47, so Phase 4 should draw that frame through the original palette.

## HD pack format (version 1)

A folder (later also a zip) with:

```
pack.ini                             name, version, scale (2, 4, 6, 8, ...)
by-fingerprint/<16 hex>.png          art for an image used by more than one frame
by-fingerprint/<16 hex>.mask.png     its colormask
af/FIGHTR2/move12/sprite4.png        art for one frame (path key)
af/FIGHTR2/move12/sprite4.mask.png   its colormask
<any art>.ini                        optional per image: scale, bleed_left/top/right/bottom (original pixels)
```

- **Art:** RGBA PNG, straight alpha, sRGB. Size = (original size + bleed) × scale. The original's origin (`sprite.pos`)
  is the anchor: the art is drawn into the original's rectangle, extended by the bleed.
- **Colormask:** same size; R, G, B = how much of the pilot's primary, secondary and tertiary colour; alpha = coverage.
  The art holds the shading of those areas in grey. Required for images drawn with pilot colours.
- **Validator rules:** every frame resolves to art (by fingerprint, then path key); the art has the expected size; a
  colormask exists where required and has the art's size; files no frame uses are orphans; a silhouette that differs
  from the original by more than 15% (pixels whose coverage differs, counted against the original's opaque pixels,
  sampled per original pixel) is a warning, so artists can still go beyond the outline on purpose.

## hdtool

```
hdtool inventory   <resource dir> <out.tsv>
hdtool export      <resource dir> <out dir>
hdtool placeholder <resource dir> <pack dir> [scale: 2, 4 or 8]
hdtool validate    <resource dir> <pack dir> [report.txt]
hdtool pack        <resource dir> <pack dir> <out dir> <file>...
hdtool check-keys  <resource dir>
```

Phase 11 added `kit`, `mock`, `validate ... --asset <file>` and `pack ... --partial --update`: see
[doc 22](22-phase11-results.md).

- **inventory:** one line per frame: path key, fingerprint, size, origin, palette ranges, pilot colours, and the
  first frame with the same image.
- **export** (for artists): every frame as RGBA preview PNG and as indexed PNG with the scene's palette (HARs with
  arena 0's), `manifest.json` (per frame: path, fingerprint, size, origin, palette ranges, pilot colours, colormask,
  same image as; per image: all paths), and one onion-skin sheet per animation (758 sheets): frames side by side,
  aligned on the origin (red cross), with the previous frame faintly behind. 46 MB.
- **placeholder:** the 3,124 images at 4× with Scale2x, in the pack format; images used once under their path key,
  others under their fingerprint; colormasks where required. 32 MB, 45 s.
- **validate:** the rules above, then coverage and texture budget per file. Exit code 1 on missing frames, errors or
  orphans.
- **pack:** per game file, all its images in one KTX2 texture array (RGBA8 sRGB, premultiplied alpha, one level),
  colormasks in a second array with the same layout, and `atlas.tsv` with the layer and rectangle of every frame.
  Shelf packing with 2 transparent texels around every image; the page is the smallest power of two from 256 to 4096
  that holds the file, larger files get several 4096 layers.

## Checks done

- Unit tests: 309 tests / 8,102 asserts, Debug and Release (5 new: fingerprint reference values, fingerprint
  depends on shape and pixels, path keys, sprite fingerprint and copies, Scale2x cases).
- `check-keys`: the game and the inventory agree on all 5,141 frames.
- Frames with equal fingerprints were compared pixel by pixel on every run: no collisions.
- KTX2 output checked by an independent script (identifier, vkFormat 43, sizes, level offset and length,
  data format descriptor with sRGB transfer and premultiplied flag; every rectangle inside its layer, rectangles
  disjoint, none empty, no texel with colour above its alpha) for ARENA0 (1024², 1 layer), MAIN (2048²),
  FIGHTR3 (4096², with colormask) and FIGHTR10 (two 4096² layers).
- Export in Debug and Release: identical output.
- Deliberately broken packs, each caught by `validate`: missing colormask (error), missing frame (missing), extra
  file (orphan), art of the wrong size (error), two frames of the same size swapped (silhouette warning).
- The bug the last check found during development: an image used by a HAR and by MELEE got no colormask, because
  only the first frame of the image was looked at. The colormask is now decided per image over all its frames.
- Full suite (`ctest -E soak`, 159 tests incl. all REC, rec-hd, screenshot and hd tests): passed in Release and Debug at
  `-j 8`. After the last tool change the `hd` tests were run again in both configurations.

## Texture budget

From `hdtool validate` on the 4× placeholder pack (art and colormasks; BC7 = 1 byte per texel in 4×4 blocks):

```
file        frames  images covered  coverage  orig texels    art Mtex    RGBA8 MB      BC7 MB
ARENA0          34      27      34    100.0%        25830        0.41         1.6         0.4
ARENA1          59      52      59    100.0%        75884        1.21         4.6         1.2
ARENA2          62      55      62    100.0%       152263        2.44         9.3         2.3
ARENA3         109      97     109    100.0%        91694        1.47         5.6         1.4
ARENA4         115      59     115    100.0%       229753        6.89        26.3         6.6
CREDITS         17      16      17    100.0%        47502        0.76         2.9         0.7
END              1       1       1    100.0%        17399        0.28         1.1         0.3
END1           242     214     242    100.0%       866700       13.87        52.9        13.2
END2            74      73      74    100.0%        40348        0.65         2.5         0.6
INTRO           24      24      24    100.0%       365517        5.85        22.3         5.6
KATUSHAI        67      66      67    100.0%      2140322       34.25       130.6        32.7
MAIN            20      20      20    100.0%        77709        1.24         4.7         1.2
MECHLAB        292     281     292    100.0%      1875095       56.84       216.8        54.2
MELEE           94      94      94    100.0%       527528       15.66        59.7        14.9
NEWSROOM         6       6       6    100.0%        24252        0.39         1.5         0.4
NORTH_AM        18      18      18    100.0%       407681        6.52        24.9         6.2
VS              50      50      50    100.0%       276348        7.67        29.2         7.3
WAR            244     244     244    100.0%      1079856       17.28        65.9        16.5
WORLD          123     123     123    100.0%      1567045       25.07        95.6        23.9
FIGHTR0        306     258     306    100.0%       694672       21.97        83.8        21.0
FIGHTR1        359     260     359    100.0%      1138676       36.11       137.7        34.4
FIGHTR2        299     246     299    100.0%      1209075       38.49       146.8        36.7
FIGHTR3        257     194     257    100.0%       690638       21.90        83.5        20.9
FIGHTR4        340     268     340    100.0%      1123702       34.41       131.3        32.8
FIGHTR5        352     259     352    100.0%      1056414       33.56       128.0        32.0
FIGHTR6        302     275     302    100.0%       877985       27.89       106.4        26.6
FIGHTR7        370     250     370    100.0%      1101940       35.06       133.7        33.4
FIGHTR8        277     231     277    100.0%      1122962       35.73       136.3        34.1
FIGHTR9        313     242     313    100.0%       682469       21.48        81.9        20.5
FIGHTR10       315     293     315    100.0%      1507919       47.97       183.0        45.7
all           5141    3124    5141    100.0%     20343177      533.82      2036.4       509.1
```

Each row is what loading that file on its own needs, including images it shares with other files; the
last row counts every image once. The tournament scenes (KATUSHAI, NORTH_AM, WAR, WORLD) are loaded by the
tournament files. MECHLAB, MELEE and VS are large because their HAR images carry colormasks.

Without bleed, albedo alone is 20,343,177 texels × scale²: about 310 MB at 4×, 698 MB at 6× and 1,242 MB at 8× in BC7,
plus the colormasks. Per scene only the files in use need to be loaded. The largest fight, FIGHTR10 against FIGHTR2 in ARENA4, needs
45.7 + 36.7 + 6.6 = 89 MB at 4× in BC7 (HUD and fonts not included). All files together are 509 MB at 4× and about
2 GB at 8× in BC7, so per-scene loading (doc 08) is the plan from the start.

## Not done / open

- **BC7 compression.** The packer writes uncompressed RGBA8 KTX2. BC7 needs an encoder (for example `bc7enc_rdo` or
  Basis Universal, both permissive licences) as a new dependency. I did not add one without your approval. The budget
  above already gives BC7 sizes.
- **Loading HD packs in the game.** That is the HD renderer, Phase 4. The pack format and the atlas index are ready
  for it.
- **Placeholder quality.** Scale2x is simpler than xBR or ScaleFX, which look smoother at 4×. Enough for
  testing the pipeline.
- **In-game viewer** (doc 06 §5.4 item 4) belongs with the HD renderer.
