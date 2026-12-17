# 09 — Roadmap, Dependencies, Technical Debt & Risks

Each phase ends with an **exit gate**. A phase isn't started until the previous gate passes, and no phase implements more than one major system. Every phase must keep **all REC tests and per-tick hash traces identical** unless the phase explicitly says otherwise.

## 1. Phases

### Phase 0: Baseline & safety net (no gameplay or visual change)
- Set up a Windows toolchain (Git, CMake, MSVC Build Tools, vcpkg). Fork the repo and pin the upstream commit.
- Build Debug and Release with `-DUSE_TESTS=ON -DUSE_TOOLS=ON`; run the unit tests.
- **Port the REC runner to CTest**, so RECs run on Windows and Linux through `ctest`.
- **Per-tick hash traces:** add a `--state-trace` option that writes `tick, arena_state_hash` (plus a full-state hash) for each REC; commit golden traces. *(Done: see doc 10.)*
- **Classic golden images:** a screenshot at chosen ticks of selected RECs under a software GL, stored as goldens.
- **Determinism soak:** fixed-seed AI-vs-AI matches for every HAR pair, with hash traces.
- **Exit gate:** all suites green on Windows and Linux CI; goldens committed.

### Phase 1: Simulation/presentation seam (no visual change)
- Render snapshot struct and builder (doc 08 §2), double-buffered.
- Classic renderer path driven from the snapshot.
- Screen shake moved from `video_move_target`-in-tick to snapshot → renderer.
- Presentation event queue fed from HAR hooks; suppressed for `offscreen` and replay states.
- A separate presentation RNG.
- **Exit gate:** hash traces identical, classic golden images **pixel-identical**, no new allocations per frame (checked with an allocator counter). *(Done: see doc 11.)*

### Phase 2: Decouple collision from displayed art
- Original surface always used for `intersect.c` and `object_get_size`; mod/HD textures stored separately.
- Gameplay mods (ini/hitcoords) keep their behaviour; *visual* sprite replacements stop affecting gameplay.
- **Exit gate:** REC suite passes **with a 4× placeholder HD pack loaded**; hash traces identical with and without the pack. *(Done: see doc 12.)*
- *Note:* this changes upstream mod behaviour (HD sprite mods currently alter hitboxes). Discuss with upstream if contributing back.

### Phase 3: Frame identity, exporter, HD pack format, placeholder pack
- `frame_key` (path key + fingerprint) on every sprite.
- Exporter and manifest, onion-skin sheets, validator, packer (KTX2/BC7) (doc 06 §5).
- Auto-upscaled placeholder pack for all HARs and scenes.
- **Exit gate:** 100% frame coverage report for the placeholder pack; frame inventory and texture budget known. *(Done: see doc 13. The packer writes uncompressed RGBA8 KTX2 for now; BC7 needs an encoder library, see doc 13.)*

### Phase 4: HD renderer skeleton (`opengl3_hd`)
- RGBA texture-array atlas, instanced sprites, premultiplied alpha; fallback to original sprites through the palette.
- Shader versions of colormask recolouring, translucency, glow, flashes and fades. Classic-style shadows to begin with.
- Runtime mode switch: Original / Original+ / HD.
- **Exit gate:** every scene renders in HD mode with the placeholder pack; Original mode is still pixel-identical; 4K at 60 Hz in the benchmark scene; REC/hash suite unchanged.

### Phase 5: Widescreen 16:9 (and 21:9 bounded)
- Camera mapping, background extension, HUD safe-area anchors, pillarboxed menus.
- **Exit gate:** no gameplay object visible outside the walls in any REC; golden images for 16:9.

### Phase 6: Smooth presentation
- Snapshot interpolation, teleport detection, frame pacing at 60/120/144 Hz, "interpolation off" option.
- **Exit gate:** frame-time variance targets met; input-to-photon latency measured and documented.

### Phase 7: Effects I: particles, hit sparks, explosions, screen shake v2
- GPU particle system with event-driven emitters; replacement for the classic scrap/spark visuals in HD mode.
- **Exit gate:** rollback test (forced rewind and replay) shows no duplicated or missing effects; hashes unchanged.

### Phase 8: Effects II: lighting & shadows
- Normal/emissive maps, arena key light, dynamic lights from events, soft contact shadows, bloom and tone mapping.
- **Exit gate:** performance targets met with effects on; all effects toggleable. *(Done: see [doc 19](19-phase8-results.md). Placeholder normal maps only; real normal and emissive maps come with the art.)*

### Phase 9: 2.5D arenas & environmental effects
- Layered parallax backgrounds with depth, per-arena ambient effects (fire pit embers, power plant arcs, weather), hazard visuals driven by BK hazard events.
- **Exit gate:** parallax never moves the gameplay plane; hazard visuals line up with the hazard hit timing in RECs. *(Done: see [doc 20](20-phase9-results.md). Placeholder layers cut from the original backgrounds; real layered art comes with the art.)*

### Phase 10: Modern HUD
- Screen-space HUD with SDF fonts, animated bars in presentation time, round/announcer graphics, menu reskin path.
- **Exit gate:** HUD values match the simulation every tick (automated check against the snapshot). *(Done: see [doc 21](21-phase10-results.md). Bars, damage trail, SDF letters from the OMF font and a pack theme; `--hud-check` in every REC and rollback test. Round tokens, portraits and announcements stay sprites, menus stay classic.)*

### Phase 11: Art integration (per robot, per arena) — by your artists
- The pipeline, validator and in-game viewer support artist iteration; one HAR goes end to end first as a pilot.
- **Exit gate per asset:** validator clean (coverage, silhouette diff, anchors), visual review in the viewer. *(Pipeline done: see [doc 22](22-phase11-results.md). Kit, `validate --asset`, viewer, `pack --partial --update`, and a Jaguar pilot with a pretend delivery. The real art, and where it comes from, is still open.)*

### Phase 12: Windows release packaging
- Installer, `%APPDATA%` user data, optional HD pack downloads, first-run settings, optional signing.
- *Done before Phases 8–11, so that later work starts from a working release ([doc 18](18-phase12-results.md)).
  Pack downloads and signing are not done yet.*

## 2. Dependency graph

```
P0 ──> P1 ──> P2 ──> P3 ──> P4 ──┬──> P5 ──> P10
                                 ├──> P6
                                 ├──> P7 ──> P8 ──> P9
                                 └──> P11 (art, continuous once P3+P4 exist)
                         all ──> P12
```

P5, P6 and P7 are independent of each other after P4 and can run in any order, one at a time.

## 3. Technical debt observed

| Item | Location | Effect on this project |
|---|---|---|
| Render traversal reads live simulation objects and writes `cur_surface` | `object.c:353` | Fixed by snapshot (P1) |
| Simulation calls into video (`video_move_target`) | `game_state.c:1055` | P1 |
| Visual effects as game objects (trails, portraits, scrap rain) | `har.c:2072`, `arena.c:1843`, `arena.c:1357` | Keep for classic parity; HD hides or replaces them by flag |
| Global RNG used by simulation, not part of game_state | `har.c:578,1083`, `arena.c:361,633`, AI | Presentation needs its own RNG; possible rollback hazard upstream |
| Floats in simulation-adjacent code | `arena.c:1274,1364`, `object.c:139` | Don't add more; watch cross-platform netplay |
| Mod HD sprites change hitboxes | `resources/animation.c:58` | P2 |
| Hard-coded 320×200 in many places (`NATIVE_W/H` defined twice, in `video.h` and `gl3_renderer.c`) | video, GUI | The HD renderer keeps logical 320×200; HUD rewrite in P10 |
| One 2048² atlas; drops sprites silently when full | `texture_atlas.c:57` | The HD renderer uses its own texture arrays |
| Synchronous screenshot readback | `gl3_renderer.c:385` | Minor |
| REC runner bash-only | `run_rectests.sh` | P0 |
| `object_create_static` marked "GET RID" | `object.c:104` | None |

## 4. Risk register

| # | Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|---|
| R1 | HD art changes gameplay (collision coupling) | High if unaddressed | Critical | P2 split; REC suite with an HD pack loaded as a permanent CI job |
| R2 | New presentation code consumes the simulation RNG or creates objects → replay/netplay desync | Medium | Critical | Separate RNG; ban `object_create` in renderer code (lint/grep check); hash traces in CI |
| R3 | Seam refactor (P1) subtly reorders the simulation | Medium | High | Golden hash traces + golden images; small reviewed commits |
| R4 | Art volume: hundreds of frames per HAR × 11 HARs + arenas, all of which must stay consistent | High | High (schedule/cost) | Frame inventory first (P3); placeholder pack; one pilot HAR; validator silhouette diff; in-betweens optional |
| R5 | Palette effects (player colours, flashes, Shadow translucency, Chronos stasis) don't translate to RGBA art | Medium | Medium | Colormask channels, shader re-implementation, per-effect golden comparisons vs classic |
| R6 | Texture memory/streaming at 4K | Medium | Medium | BC7/BC5, per-scene loading, tiered pack scales, budget report from the packer |
| R7 | Interpolation adds perceived input latency | Medium | Medium | Toggle; measure; default on for single player, off for netplay if needed |
| R8 | Diverging from upstream OpenOMF makes updates hard | Medium | Medium | Isolate new code in new directories/plugins; keep seam patches small; offer them upstream |
| R9 | Widescreen reveals content outside the original frame (spawn positions, off-screen projectiles, intro animations) | Medium | Low/Med | Extended backgrounds plus masking; REC-based visual checks |
| R10 | Licensing and branding: the remaster is built on MIT-licensed OpenOMF and the freeware game data; the name and trademarks may still be owned by others | Unknown | High for distribution | Legal check before any public release or naming decision |
| R11 | Conflicting briefs (C vs TypeScript stack) | Already present | High | Decide before Phase 0 (doc 00 §3) |
| R12 | GL 3.3 limits for advanced effects on some Windows drivers | Low | Medium | Keep the snapshot API-neutral; a D3D11 or Vulkan back end is possible later behind the same plugin interface |
