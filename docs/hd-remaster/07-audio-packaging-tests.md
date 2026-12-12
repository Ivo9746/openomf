# 07 — Audio, Windows Packaging, Test Coverage

## 1. Audio architecture

```
game code ──> game_state_play_sound(id, opts) ──> sound_tracker (per game_state, cloned for rollback)
                                                     │  records {tick, id, opts}; offscreen states don't play
                                                     ▼
                                                 audio.c API ──> backend plugin (SDL_mixer | null)
music: scene → music_tracker → music_source (PSM via libxmp | Opus via opusfile, from mods)
UI:    audio_play_sound_simple(id, pan)
```

- **Backends** (`src/audio/backends/`) follow the same plugin pattern as the renderers: `sdl`, plus `null` for tests (selected with `--force-audio-backend=NULL`).
- **Sources:** `dat_source` (SOUNDS.DAT samples), `psm_source` (tracker modules with a resampler option), `opus_source` (replacement soundtracks).
- **Rollback safety:** after a rewind and replay, `sound_tracker_merge` reconciles sounds already playing with the re-simulated ones, so sounds aren't doubled.
- **Positional panning:** `(x − 160) · 100 / 160`, computed from the object's position in 320-wide space (`game_state.c:927`). Animation tags give per-sound volume, pitch and pan.

**Remaster notes:**

- No changes to gameplay timing are needed.
- With widescreen, panning should stay mapped to the 320-wide playfield, not the wider view.
- New HD effects (explosion rumble, impact layers) should use a **separate presentation sound channel** driven by presentation events. They must not go through `sound_tracker`, which is simulation state.
- Brief B's Web Audio/AudioWorklet stack only matters if the TypeScript route is chosen.

## 2. Windows build & packaging (current)

| Item | Current state |
|---|---|
| Toolchains | MSVC (`/W4 /WX`, vcpkg `x64-windows-static`), MinGW (static libgcc) |
| Dependencies | vcpkg manifest with features (`use-tests`, `miniupnpc`, `natpmp`, `confuse`, `ci-deps`) and custom ports in `vcpkg-ports/` |
| Output | `openomf.exe` (GUI subsystem in Release; console in Debug), `shaders/`, `resources/` (game data + `openomf.bk` + `gamecontrollerdb.txt`), `mods/` (music mod), docs. A flat `openomf/` folder zipped by CI (`build_msvc/action.yaml`) |
| Icon / resources | `resources/icons/openomf.rc` |
| Installer, code signing, auto-update | **None found** |
| Releases | `.github/workflows/release.yml` (Windows, Linux deb/AppImage, macOS, PSP) |

**Remaster packaging needs:**

- An installer (MSIX or Inno Setup/WiX) that puts the binaries in Program Files and user data/config in `%APPDATA%`. `PATHS.md` already separates these.
- HD packs as separate, optionally downloadable archives (they'll be large).
- Optional code signing.
- A first-run settings screen (renderer mode, resolution, refresh rate).

## 3. Test coverage

| Suite | Runner | Content | Runs in CI |
|---|---|---|---|
| Unit tests | CUnit, `ctest` (`-DUSE_TESTS=ON`) | 26 files, ~290 test registrations: formats (AF, BK, palette, REC, TRN), script parser/reader (with a large parser string corpus), sound tracker, text layout/markup, containers, strings, paths, fixed-point string conversion, sprite packer, CP437 | Yes: Clang 22 with clang-tidy + ASan/UBSan, and GCC (`compilation.yml`) |
| REC regression | `run_rectests.sh` (bash) → `openomf --force-renderer=NULL --force-audio-backend=NULL --warp --play X.REC` | **69 combat tests + 1 must-fail control**: throws, rehits/juggles, wall slams, stuns, projectiles, block rules, per-HAR special moves, destructions, round start timing, input buffering | Yes, Linux (`functional.yml`) |
| Menu smoke | pytest + pexpect, driven through the console | Scene transitions (menu, mechlab, …) | Yes, Linux |
| Static checks | clang-format, clang-tidy, sanitizers | Style, bugs, memory errors | Yes |

### Gaps

| Gap | Impact for the remaster |
|---|---|
| **No rendering tests** (no golden images; the null renderer is used everywhere) | Can't prove "Classic mode unchanged" or catch HD regressions. Needs golden-image tests (software GL/Mesa llvmpipe or WARP on Windows). |
| REC tests check **assertions at chosen ticks**, not the whole state trace | A change can alter intermediate behaviour and still pass. Needs **per-tick `arena_state_hash` golden traces** for every REC. |
| REC runner is bash-only; REC tests run only on Linux CI | Windows/MSVC builds are never gameplay-verified. Needs a CTest-based runner so `ctest` runs RECs on every platform. |
| No AI-vs-AI long-run determinism test | Needed to catch RNG misuse by new code: fixed-seed AI demo matches, hash compared. |
| No rollback/netplay determinism test | HD presentation events must be safe under rewind and replay. Needs a test that runs rewind/replay and checks hashes. |
| No performance tests | 4K/144 Hz targets. Needs frame-time capture in an automated benchmark scene. |
| Coverage of tournament progression/economy logic is thin (mechlab economy, score) | The briefs require preserving tournament mechanics. Needs unit tests around `har_economy.c` and `score.c`. |
