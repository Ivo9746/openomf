# 06 — Asset Formats & HD Asset Pipeline

## 1. Original data

OMF 2097 was released as freeware in 1999. OpenOMF doesn't ship the data in the repo: CI downloads `openomf-assets.zip` (`.github/actions/assets`) and installs it into `resources/`. Paths are documented in `PATHS.md`; `OPENOMF_RESOURCE_PATH` overrides them.

| File(s) | Format module | Content |
|---|---|---|
| `FIGHTR0.AF` – `FIGHTR10.AF` | `formats/af.c`, `move.c` | HAR stats, up to 70 moves, animations, hit points, sound table |
| `INTRO.BK`, `MAIN.BK`, `ARENA0–4.BK`, `NEWSROOM.BK`, `END*.BK`, `CREDITS.BK`, `MECHLAB.BK`, `MELEE.BK`, `VS.BK` | `formats/bk.c`, `bkanim.c` | Scene background (320×200 indexed), ≤ 8 palettes + remaps, ≤ 50 animations |
| `openomf.bk` | same | OpenOMF's own intro scene (in repo `resources/`) |
| `SOUNDS.DAT` | `formats/sounds.c` | ~300 PCM samples |
| `MENU.PSM`, `END.PSM`, `ARENA0–4.PSM` | libxmp | Tracker music |
| `GRAPHCHR.DAT`, `CHARSMAL.DAT` | `formats/fonts.c` | Bitmap fonts |
| `NETFONT1/2.PCX`, `NETARENA.PCX` | `formats/pcx.c` | Lobby fonts/background |
| `ALTPALS.DAT` | `formats/altpal.c` | Alternate HAR palettes |
| `PLAYERS.PIC`, other `.PIC` | `formats/pic.c` | Pilot portraits |
| `*.TRN`, `*.CHR` | `formats/tournament.c`, `chr.c`, `pilot.c` | Tournaments, saved characters |
| `ENGLISH.DAT` / language files | `formats/language.c` | Strings (OpenOMF also builds `.LNG` from `resources/`) |
| `SETUP.CFG`, `SCORES.DAT` | `formats/setup.c`, `score.c` | Settings and high scores |
| `*.REC` | `formats/rec.c` | Match recordings (inputs + settings + pilots) |

**Sprite encoding:** RLE-packed indexed pixels with a transparent index (`formats/sprite.c`). Decoded to `sd_vga_image` and then to a `surface`. Palettes are 6-bit VGA colours (`COLOR_6TO8` expansion).

**Tools** (`tools/`, built with `-DUSE_TOOLS=ON`): `bktool`, `aftool` (dump, edit and export animations and sprites), `afdiff`, `pcxtool`, `pictool`, `rectool`, `trntool`, `chrtool`, `soundtool`, `fonttool`, `altpaltool`, `scoretool`, `setuptool`, `languagetool`, `stringparser`. These are the starting point for a frame-export tool for artists.

## 2. Mod system (already implemented, `resources/modmanager.c`)

- Mods are `.zip` files in the system or user mod directory, each with a `manifest.ini` (name, mod_api, semver, load order).
- Assets are loaded into a hashmap keyed by lowercase path. The supported overrides are:

| Path in mod zip | Effect |
|---|---|
| `fighters/<name>/<anim>/<frame>.png`, `…/<frame>-<N>x.png` (N = 2, 4, 8) | Replace an AF sprite (scale variant chosen from `find_scale_factor()`: window width / 320, capped by `fb_scale`) |
| `scenes/<name>/<anim>/<frame>[-Nx].png` | Replace a BK animation sprite |
| `fighters/common/…`, `scenes/common/…` | Shared replacements (scrap, sparks, blasts; round/fight/you win banners, dust) |
| `scenes/<name>/background.png` | Replace a scene background |
| `fighters/<name>/<frame>-hitcoords.png` | Replace hit points **and sprite origin** for a frame |
| `fighters/<name>/<move>/animdata.ini`, `header.ini` | Override move/HAR data (gameplay mods) |
| `scenes/<name>/<anim>/animdata.ini` | Override BK animation info |
| music files | Replace PSM music (Opus) |
| `tournaments/…`, `players/…` | Tournament, pilot, portrait and logo overrides |

- The official music mod (`openomf-music-mod`) is fetched and bundled by CI.

## 3. Assessment of the existing HD path

| Requirement (briefs) | Existing support | Gap |
|---|---|---|
| PNG sprites | Yes | — |
| RGBA transparency (alpha) | **No.** PNGs are quantised to the palette (`sd_vga_image_from_png_in_memory` + palette); alpha is 1-bit transparent index | Needs a true RGBA path |
| Replace by frame | Yes, by `(name, anim, frame)` path | No content fingerprint; shared/"missing" sprites need duplicates |
| Configurable scaling | Partly: `-2x/-4x/-8x` chosen from window width | Tied to `fb_scale` and the indexed FBO size |
| Original anchors | Partly: drawn in the original `render_w/h` rect | **Collision uses the HD surface** (below) |
| Texture atlas / batching | Yes, but one 2048² indexed atlas, reset per scene | Capacity |
| Classic and HD modes | Only by toggling mods | Needs a runtime mode switch independent of gameplay mods |
| Effects (player colours, flashes, shadows) on HD art | Work, because HD art is still palette-indexed | Must be re-implemented in shaders for RGBA art |

## 4. Critical defect: HD sprites change hit detection

*Fixed in Phase 2 (doc 12): replacement art is only drawn; collision and size use the original image.*

`resources/animation.c:58-62`: when a mod sprite is found, the runtime `sprite` is built **from the mod image** (`sprite_create(tmp_sprite, sp, i)`), and only `render_w/h` and `pos` are reset to the originals. As a result:

- `sprite_get_size()` → `object_get_size()` returns the **HD** width and height, which `intersect.c` uses for bounds and pixel lookup.
- `intersect()` reads **HD** pixels (`sfc->data[ycoord * sfc->w + xcoord]`) using coordinates in original pixel units, so the lookup samples the wrong region of a 2×/4× image.
- The `< 96` HAR-body-index rule then applies to the HD artist's palette choices.

That mods are disabled in netplay arenas (`game_state.c:739`) suggests this is known to affect gameplay. **Fix (Phase 2 in doc 09):** keep the original decoded surface as the collision/simulation surface and attach HD textures on the presentation side only. The REC tests must pass with HD packs loaded.

## 5. Proposed HD asset pipeline

### 5.1 Separate HD packs from gameplay mods

- **HD art packs** are presentation-only. They can never change gameplay, are always allowed (including netplay), and are loaded by the HD renderer.
- **Gameplay mods** are the existing `animdata.ini`, `header.ini` and hitcoords overrides. They keep their current rules (disabled in netplay).

### 5.2 Frame keys: path key plus fingerprint

```
path key:     af/FIGHTR2/move12/sprite4          (human readable, artist-facing)
fingerprint:  xxh64(width, height, transparent index, decoded indexed pixels) → 16 hex chars
```

*Built in Phase 3 (doc 13) with FNV-1a 64 instead of xxh64: no new dependency, speed is irrelevant for ~5,000
small frames, and the tool checks that frames with equal fingerprints really have equal pixels. Origins are
recorded as the game uses them (move 1, jumping, is shifted 60 pixels up after loading).*

- The exporter writes a **manifest** of every original frame: path key, fingerprint, size, origin offset `sprite.pos`, palette ranges used (for the player-colour masks), and reuse list.
- At load time an HD frame is resolved **by fingerprint first, then by path key**. One drawing covers all reuses, and a pack keeps working if a mod reorders frames.
- The validator reports missing frames, orphans, and frames whose silhouette diverges from the original beyond a threshold (protects the "same silhouette and proportions" art rule).

### 5.3 HD frame contents

| Map | Required | Purpose |
|---|---|---|
| `albedo` RGBA8 (premultiplied alpha), sRGB | yes | Colour |
| `colormask` R/G/B = pilot primary/secondary/tertiary colour regions | yes for images drawn with pilot colours (HARs, and indices 1–47 in arenas, MECHLAB, MELEE, NEWSROOM, VS; doc 13) | Shader recolouring that keeps per-pilot HAR colours (replaces palette ranges) |
| `normal` | optional | Dynamic lighting |
| `emissive` | optional | Glow, bloom, eyes/thrusters |
| metadata JSON | yes | Scale factor vs original (e.g. 6×), anchor = original origin, optional bleed margins (art may extend beyond original bounds, e.g. glows), optional in-between sub-frames |

**Storage:** source PNGs (artist friendly) compiled by a build tool into **KTX2/BC7** texture arrays (plus BC5 for normals) per HAR/scene, and loaded per scene.

### 5.4 Tooling (engineering deliverables)

1. **Exporter:** dumps every original frame as PNG (indexed and RGBA preview), plus the manifest, plus onion-skin reference sheets per animation for artists.
2. **Placeholder pack generator:** auto-upscales originals (xBR/ScaleFX-style) to exercise the pipeline at full scale without final art.
3. **Validator and packer:** coverage report, silhouette diff, anchor check, texture compression, budget report.
4. **In-game viewer:** cycle any animation in Classic vs HD side by side with hit points overlaid (extends the existing F6 debug overlay).
