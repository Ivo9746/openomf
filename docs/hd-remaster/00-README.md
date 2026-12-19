# OMF 2097 HD Remaster — Technical Audit of OpenOMF

**Status:** Audit only. No source code has been modified.
**Snapshot audited:** `omf2097/openomf` `master` branch, downloaded as a source archive on 2026-12-12. (Git isn't installed on this machine, so there's no commit hash. Re-check against the exact commit before implementation starts.)
**Method:** Static code reading. Nothing was built or run for this audit.

---

## 1. Documents

| # | Document | Covers (brief A / brief B deliverables) |
|---|----------|------------------------------------------|
| 01 | [Architecture overview](01-architecture.md) | Architecture overview, module map |
| 02 | [Game loop & simulation](02-game-loop-and-simulation.md) | Game loop, simulation, determinism, rollback, replays |
| 03 | [Rendering pipeline](03-rendering-pipeline.md) | Rendering system, palette emulation, HUD rendering |
| 04 | [Physics & collision](04-physics-and-collision.md) | Physics, collision, hitboxes, damage |
| 05 | [Robot animation system](05-animation-system.md) | Animation data, script language, playback |
| 06 | [Asset formats & HD asset pipeline](06-assets-and-hd-pipeline.md) | Asset formats, existing mod/HD support, fingerprinting |
| 07 | [Audio, Windows packaging, test coverage](07-audio-packaging-tests.md) | Audio architecture, packaging, test coverage |
| 08 | [Recommended HD renderer architecture](08-hd-renderer-architecture.md) | HD renderer design |
| 09 | [Roadmap, dependencies, technical debt & risks](09-roadmap-and-risks.md) | Roadmap, risk register, technical debt |
| 10 | [Phase 0 results](10-phase0-results.md) | Test baseline: state traces, soak tests, golden screenshots, CI |
| 11 | [Phase 1 results](11-phase1-results.md) | Render snapshot, classic renderer from the snapshot, presentation events |
| 12 | [Phase 2 results](12-phase2-results.md) | Collision separated from displayed art, 4× placeholder HD pack test |
| 13 | [Phase 3 results](13-phase3-results.md) | Frame keys, HD pack format, hdtool (inventory, export, placeholder, validator, packer), texture budget |
| 14 | [Phase 4 results](14-phase4-results.md) | HD renderer `OpenGL3-HD`, Original / Original+ / HD modes, scene tour, benchmark |
| 15 | [Phase 5 results](15-phase5-results.md) | Widescreen 16:9 and 21:9 for OpenGL3-HD: anchors, mirrored background, playfield clipping, HD OPTIONS menu |
| 16 | [Phase 6 results](16-phase6-results.md) | Snapshot interpolation, jump detection, frame pacing at 60/120/144 Hz, frame time and latency measurements |
| 17 | [Phase 7 results](17-phase7-results.md) | Event-driven particles (sparks, dust, explosions), rollback-safe effects and the rollback test, screen shake v2 |
| 18 | [Phase 12 results](18-phase12-results.md) | Windows release: installer and portable ZIP, first-start settings, HD pack folder in the user data, release workflow and install test |
| 19 | [Phase 8 results](19-phase8-results.md) | Arena light, light from hits and explosions, normal and emissive maps, soft contact shadows, bloom and tone curve |
| 20 | [Phase 9 results](20-phase9-results.md) | Parallax background layers, arena ambience (embers, sparks, dust, sand), glowing hazards, hazard timing check, HD options on two pages |
| 21 | [Phase 10 results](21-phase10-results.md) | HD HUD drawn at screen resolution: gradient bars with a damage trail, distance-field letters from the OMF font, widescreen corners, HUD theme in the HD pack, HUD check against the game state every tick, unlit announcements |
| 22 | [Phase 11 results](22-phase11-results.md) | The art pipeline per asset: kit for artists and art guide, `validate --asset` with anchor and normal map checks, in-game viewer (`--viewer`, F7), `pack --partial --update`, Jaguar pilot with a pretend delivery and five kinds of broken art |
| 23 | [Automatic HD art](23-automatic-art.md) | Trial: `hdtool remaster` makes HD art from the original images, with Jaguar and the stadium |

---

## 2. Executive summary: the ten findings that shape the project

1. **The simulation is already deterministic, and the project depends on that.** Physics uses 24.8 fixed-point math (`src/utils/fixedpt.h`). The tick rate is fixed and independent of the display. The match RNG is seeded. Netplay uses rollback with a per-tick state hash (`arena_state_hash`, `src/game/scenes/arena.c:831`). CI runs **69 replay (REC) regression tests plus 1 must-fail test** on every pull request. This is the foundation for "preserve original gameplay". Protect it before anything else.

2. **Simulation and rendering are only partly separated.** Game objects draw themselves from simulation state (`object_render()` → `video_draw_full()`). Some presentation work also runs inside the simulation tick:
   - Screen shake calls `video_move_target()` from the dynamic tick (`game_state.c:1052-1070`).
   - Palette effects are registered by simulation objects.
   - The HAR "trail" effect creates real game objects (`har.c:2072`).
   - HUD bars are ticked in the arena's dynamic tick.

   None of these breaks determinism today, but they have to be untangled before an independent HD renderer can be added.

3. **Collision is pixel-accurate against the original sprite pixels, so graphics data *is* gameplay data.** Hit detection (`src/game/protos/intersect.c`) maps each attacker hit point into the target's current sprite and reads the palette index there. A hit only counts if that pixel is opaque and, for robots, has an index below 96 (the HAR body colours). HD art must never be used for collision.

4. **OpenOMF's existing HD sprite support changes gameplay.** The mod manager can replace any sprite with a PNG at 2x/4x/8x (`modmanager.c:560`). The replacement becomes the sprite's surface (`resources/animation.c:58-62`). Only `render_w/h` is reset to the original size, while `sprite_get_size()` and the hit-pixel lookup use the replacement's real width, height and pixels. Upstream already turns mods off in netplay arenas "to prevent desyncs" (`game_state.c:739`). The HD design must keep the original indexed sprite for gameplay and use the HD texture only for display.

5. **The renderer emulates VGA palette hardware.** Everything is drawn as 8-bit (10-bit extended) palette indices into a 320×200×`fb_scale` framebuffer. Shaders resolve those indices to colour at the end. Many effects are palette operations: player colours, shadows, translucency, glow, flashes and fades. True-colour RGBA HD art cannot go through this path, so a parallel RGBA pipeline is needed. Each palette effect also needs a shader equivalent.

6. **Gameplay space is a fixed 320×200 4:3 plane.** Walls are at x=20 and x=300, the floor at y=190 (`arena_constraints.h`), and `NATIVE_W/H` appears in many places. Widescreen must be a presentation-only extension (wider backgrounds, re-anchored HUD), not a change to the playfield.

7. **Frames are not interpolated.** At the default speed the simulation ticks every 28 ms (~35.7 Hz, see doc 02). The renderer draws the latest state every vsync, so on a 60 Hz display frames repeat unevenly. Smooth presentation needs interpolation between the previous and current tick, done entirely on the render side.

8. **The renderer is already a plugin.** `src/video/renderers/renderer.h` defines an interface with two implementations, `opengl3` and `null`, selected at build time and at runtime. A new HD renderer can be added there without touching gameplay code, after the seam work in findings 2 and 4.

9. **Random numbers are shared.** Both the per-match RNG (`gs->rand`) and the global RNG (`rand_int`, `rand_float`) are called from simulation code: scrap, sparks, AI, hazards. Any new visual effect that draws from either one will desync replays and netplay. Presentation code needs its own RNG.

10. **Windows builds already work in CI** (MSVC + vcpkg static triplets, MinGW) and produce a zip package. There's no installer. The original game data isn't stored in the repository; CI downloads the freeware OMF 2097 data package at build time.

---

## 3. The two briefs conflict: technology stack decision

Two briefs were supplied, and they ask for incompatible stacks:

| | **Brief A** | **Brief B** |
|---|---|---|
| Language | C/C++ | TypeScript |
| Base | Build on OpenOMF | OpenOMF + "existing OMF Remastered implementation" as *reference* |
| Rendering | Modern HD pipeline (unspecified API) | WebGL2 |
| Shell | Native | Tauri 2 + Rust |
| Tests | Regression tests for combat | Vitest |

**Recommendation: Brief A. Extend OpenOMF in C with a new HD renderer plugin.**

- **Reasons:**
  - Gameplay accuracy is the top requirement. OpenOMF has spent years matching the original, and that behaviour lives in about 2,650 lines of HAR logic (`har.c`), a 154-tag animation script language, about 2,600 lines of AI, and quirks pinned down by REC tests.
  - A TypeScript port would have to re-derive all of that. The 70 REC tests would only help once the TS port could load REC files and reproduce tick-exact behaviour, which is the hardest part of the job.
  - The renderer seam already exists (finding 8). The GL 3.3 core profile is a reasonable baseline on Windows and can be extended later (GL 4.x features, or a D3D11/Vulkan back end behind the same interface).
- **If a web/Tauri shell is still wanted,** the cheapest route is to compile the unchanged C simulation to WebAssembly and put a WebGL2 renderer on top. That keeps one source of truth for gameplay. It should be a separate decision after the HD renderer exists natively.
- **"OMF Remastered implementation":** Brief B mentions this, but no such project was found or supplied. If it exists, please share the link so it can be reviewed as a reference.

---

## 4. Scope note on artwork

The engine, renderer, asset pipeline, tools, tests and packaging are all engineering work that can be done here. **The HD robot, arena and HUD artwork itself has to come from your artists.** I won't redraw the original game's characters or arenas. To build and test the pipeline I'll use placeholder art: automatically upscaled originals and simple debug textures. The pipeline in doc 06 is designed so artists can deliver frame-by-frame replacements and the tools can check them against the original frames.

---

## 5. What is needed before implementation

1. **Approval of the stack** (recommended: Brief A, extend OpenOMF in C).
2. **Approval of the roadmap's Phase 0–2** (doc 09). These phases build the baseline, separate simulation from presentation, and stop HD sprites from affecting collision. No visual features come before they're done and verified.
3. A Windows toolchain on this machine (Git, CMake, Visual Studio Build Tools or MinGW, vcpkg) and a decision on where the fork lives (your GitHub account or local only).
