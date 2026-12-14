# 12 — Phase 2 results: collision separated from displayed art

Branch `hd/phase2-collision-art`, based on the Phase 1 branch (`00c78283`).
Built and tested on Windows 11 with MSVC 14.44, as in Phase 0 and 1.

**No gameplay or visual change without mods.** All goldens from Phase 0 and 1 are unchanged.
**With sprite mods, the art they replace is still drawn, but it no longer changes gameplay.**

## The defect (doc 06 §4)

When a mod replaced a sprite (`fighters/<name>/<anim>/<frame>.png`, `scenes/<name>/...`), `animation_create()` built the
runtime sprite from the mod's image and only reset the drawing size and origin to the original's. Collision
(`intersect()`), `object_get_size()` and everything that uses it (AI projectile checks, dust positions) then read the
mod's pixels and size. An HD image at 4× was therefore 4× as large for collision, and its pixels were sampled at
original-resolution coordinates.

## What changed

| Item | Where | Notes |
|---|---|---|
| Original image kept for collision | `resources/sprite.[ch]` | `sprite.data` stays what is drawn. When a mod replaces it, the new field `sprite.collision` holds the original image. `sprite_get_collision_surface()` returns the original in both cases, and `sprite_get_size()` its size. Copies and references keep both. |
| Replacement only drawn | `resources/animation.c` | The sprite is always created from the game data; a mod image is attached with `sprite_set_replacement()`, drawn in the original's rectangle as before. |
| Collision reads the original | `game/protos/intersect.c` | |
| Surface edits done to both | `arena.c` (scrap palette remap), `har.c` (shadow trail mask) | So the original stays exactly what it would be without the mod. |
| Placeholder HD pack | `tools/hdplaceholder` | Builds a mod with every frame of all 11 HARs and all 5 arenas (3,251 frames) at 4× size with an opaque border one original pixel wide, so the silhouette differs from the original. Plain `<frame>.png` names, so it is used at every window size. 7 MB. |
| Tests with the pack | `cmake-scripts/RecTests.cmake`, `RunRecTest.cmake` | `hdpack.build` builds the pack; `rec-hd.<NAME>` (69) plays each REC with it installed and must match the same state-trace and presentation goldens. The test fails if the game used no sprite from the pack. |
| Clearer REC failures | `RunRecTest.cmake` | A failed REC assertion now prints the game's `RECTEST Failed on tick ...` line; before, it was only in the log file. |
| Unit tests | `testing/test_sprite_replacement.c` | Sprite without replacement; replacement drawn while the original collides (also after a second replacement); copies and references keep the original. |

**Unchanged on purpose:** gameplay mods keep their behaviour: `animdata.ini`, `header.ini` and `-hitcoords.png`
overlays still change hit coordinates and sprite origins, and mods are still disabled in netplay arenas. Scene
backgrounds and pilot photos from mods are not used for collision and were not touched.

**Behaviour change for existing mods:** a sprite mod can no longer change hitboxes by accident. Anyone relying on
that must use a `-hitcoords.png` overlay instead. If this goes upstream, it needs to be discussed there (doc 09).

## Results

| Suite | Debug | Release |
|---|---|---|
| Unit tests (CUnit, 304 tests / 8041 asserts; 3 new) | pass | pass |
| `rec.*`: 70 REC replays without mods, state traces and presentation events | identical to the Phase 0/1 goldens | identical |
| `rec-hd.*`: 69 REC replays with the 4× placeholder pack | identical to the **same** goldens | identical |
| `soak.demo` and `soak.<har>` (126 matches) | identical to the Phase 0 goldens | identical |
| Golden screenshots (12 RECs, 48 images) | pixel-identical | pixel-identical |

The complete suite (165 tests, including `hdpack.build`) passed twice in Release and once in Debug, with at most
8 tests in parallel. No golden file was changed.

### Does the pack really reach collision?

Without the fix (collision reading the replacement image again, everything else the same), with the pack:

| | Tests | Failed |
|---|---|---|
| `rec.*` (no pack) | 69 | 0 |
| `rec-hd.*` (with pack) | 69 | **57**: 26 state traces differ, 31 REC assertions fail (for example `AIR_STOP`: "RECTEST Failed on tick 179") |

With the fix, all 69 `rec-hd.*` tests match the goldens. Per fight the game took 550-650 sprites from the pack.

A screenshot of `AIR-HIT` at tick 199 through OpenGL3 on llvmpipe, with the pack: the state trace matches the golden,
and the placeholder art (bordered frames) is drawn in place of the original sprites, so mod art still shows.
