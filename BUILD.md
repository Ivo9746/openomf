# OpenOMF Installation

### Dependencies

Use at least GCC 9 or Clang 10. MSVC is also supported, namely the version that ships with VS2022's (or higher) Build Tools.

Required:
* SDL2 (>=2.0.16): http://www.libsdl.org/download-2.0.php
* confuse: http://www.nongnu.org/confuse/
* Enet: http://enet.bespin.org/
* libpng: http://www.libpng.org/pub/png/libpng.html
* zlib: http://www.zlib.net/ (for libpng)
* SDL2_Mixer (>=2.6.0): https://github.com/libsdl-org/SDL_mixer
* libxmp: https://github.com/cmatsuoka/libxmp
* opusfile: https://github.com/xiph/opusfile


On Windows, a `vcpkg` installation is required. In turn, `vcpkg` can be used in Manifest mode to pull the required dependencies.
Replace `C:\vcpkg` with a directory of your choice, if needed.

```
git clone https://github.com/microsoft/vcpkg.git C:\vcpkg
C:\vcpkg\bootstrap-vcpkg.bat
```

On Ubuntu, it is possible to pull the libraries using apt-get.
```
apt-get install cmake libcunit1-dev libsdl2-mixer-dev libconfuse-dev libenet-dev libsdl2-dev libxmp-dev libpng-dev libopusfile-dev libepoxy-dev libminiupnpc-dev libnatpmp-dev
```

On Mac, you can use brew:
```
brew install cmake cunit sdl2_mixer confuse enet sdl2 libxmp libpng opusfile libepoxy
```

### Acquiring the sources

Latest OpenOMF source can be acquired with the "git clone" command below.

```
git clone https://github.com/omf2097/openomf.git
```

To retrieve the latest source that compiles but will be out of date, see the
[releases](https://github.com/omf2097/openomf/releases) section of OpenOMF
project in GitHub.

### Compiling

To compile on Windows, use the "x64 Native Tools Command Prompt for VS":

```
cd C:\path\to\openomf
cmake -B build -S . --toolchain C:\vcpkg\scripts\buildsystems\vcpkg.cmake
cmake --build build
```

To compile on other operating systems (change install prefix if necessary):

```
$ mkdir -p build
$ cd build
$ cmake -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr/local ..
$ make
$ make install
```

Some useful CMake flags:

| Flag                 | Description                             | Choices         | Default |
|----------------------|-----------------------------------------|-----------------|---------|
| CMAKE_BUILD_TYPE     | Chooses between build types             | -/Debug/Release | -       |
| CMAKE_INSTALL_PREFIX | Installation path                       | -               | -       |
| USE_TESTS            | Enables unittests (dev only!)           | On/Off          | Off     |
| USE_TOOLS            | Enables format editor tools (dev only!) | On/Off          | Off     |
| USE_SANITIZERS       | Enables asan and ubsan (dev only!)      | On/Off          | Off     |
| USE_FORMAT           | Enables clang-format (dev only!)        | On/Off          | Off     |
| USE_TIDY             | Enables clang-tidy (dev only!)          | On/Off          | Off     |
| OMF_TEST_ASSETS      | Game data for REC tests (zip or folder) | path            | -       |
| OMF_TEST_MESA_DIR    | Windows: Mesa DLLs for screenshot tests | path            | -       |
| OMF_SCREENSHOT_TESTS | Screenshot tests with the system GL     | On/Off          | Off     |

Note that when USE_FORMAT is selected, you can run command "make clangformat" to run code
formatter to the entire codebase.

### Running the tests

With `USE_TESTS=ON`, `ctest` runs the unit tests. Test-enabled builds also include the NULL renderer
and audio backend in every configuration, so the game can run headless in Debug and Release alike.

When the original game data is available (`-DOMF_TEST_ASSETS=/path/to/openomf-assets.zip`, unpacked into
`<build>/resources` at configure time), CTest also registers:

- `rec.<NAME>`: plays `rectests/<NAME>.REC`, fails on any REC assertion, and compares the per-tick
  simulation state trace (`--state-trace`) with the golden file `rectests/traces/<NAME>.trace`. It also
  compares what the renderer receives (`--presentation-trace`: hits, blocks, landings, HUD values, screen shake)
  with `rectests/presentation/<NAME>.events`, and fails if building or drawing a frame allocated memory.
- `soak.demo`: plays seeded AI-vs-AI demo matches (`--demo-soak`) twice; both runs must produce the same
  trace, and it must match `rectests/traces/soak-demo-<n>.trace`.
- `rec-hd.<NAME>`: the same REC with a placeholder HD sprite pack installed as a mod (built by the test
  `hdpack.build` with `tools/hdplaceholder`: every HAR and arena frame replaced by a 4x copy with a border). Replacement
  art is only drawn, never used for collision, so it must match the same goldens.
- `hdtool.*` (label `hd`): the HD pack tooling (`tools/hdtool`, see `docs/hd-remaster/13-phase3-results.md`) on the
  game data: `inventory` lists every original frame; `check-keys` checks that the game's own loaders give every frame
  the same key and fingerprint; `export` writes the artist export; `placeholder` builds a 4x placeholder pack;
  `validate` must report 100% coverage with no errors; `pack` builds KTX2 texture arrays for two files. Output in
  `<build>/hd-<config>/`. `placeholder-2x` and `pack-all` build a 2x pack of every file (about 1.6 GB) for the HD
  renderer tests below.
- `soak.<har>`: the same, with player 1 fixed to one HAR against all 11 (`--demo-soak-har`); together the 11 tests
  cover all 121 pairings. These goldens keep every 50th tick plus an MD5 over all ticks of each match.
- `shot.<NAME>` (only with Mesa, see below): plays a REC through the OpenGL3 renderer, captures the screen
  right after given arena ticks (`--screenshot-at`) and compares the pixels with
  `rectests/screenshots/<NAME>/`. Rendering must also leave the state trace unchanged.
- `shot-plus.<NAME>` (only with Mesa): the same through the OpenGL3-HD renderer without an HD pack (Original+), against
  the same goldens.
- `shot-hd.<NAME>` and `tour.scenes` (labels `shot` and `hd`, only with Mesa): OpenGL3-HD with the 2x pack against
  `rectests/screenshots-hd/`. `tour.scenes` shows every scene (`--scene-tour`) in Original, Original+ and HD mode;
  Original+ must equal Original. Set `OMF_UPDATE_GOLDENS=1` to rewrite the HD goldens. See
  `docs/hd-remaster/14-phase4-results.md`.
- `shot-wide.<NAME>` (labels `shot` and `wide`, only with Mesa): OpenGL3-HD without a pack, with `--widescreen
  --window=640x360` (16:9), against `rectests/screenshots-wide/<NAME>/`. `tour.scenes` also runs the scene tour in
  widescreen against `rectests/screenshots-wide/tour/`. See `docs/hd-remaster/15-phase5-results.md`.
- `shot-interp.<NAME>` (labels `shot` and `interp`, only with Mesa): OpenGL3-HD without a pack, each capture drawn halfway
  between two ticks (`--screenshot-alpha=0.5`), against `rectests/screenshots-interp/<NAME>/`. `shot-interp-off.AIR-HIT`
  checks that `--no-interpolation` gives the Original images. See `docs/hd-remaster/16-phase6-results.md`.
- `shot-fx.<NAME>` (labels `shot` and `fx`, only with Mesa): OpenGL3-HD without a pack, with particles and smooth
  screen shake, captures halfway between two ticks just after hits, blocks, wall slams and a destruction, against
  `rectests/screenshots-fx/<NAME>/`. All other screenshot tests run with `--particles=off --shake=classic`.
- `rollback.<NAME>` (label `rollback`): each REC with `--rollback-test=7`: every 7 ticks of a fight the game goes back
  and runs the ticks again out of sight. The states must be the same, the goldens must still match, and each effect
  must be shown exactly once. See `docs/hd-remaster/17-phase7-results.md`.

The screenshot tests need Mesa's software rasterizer (llvmpipe), so the images do not depend on the GPU or
its driver. The test refuses to compare when the log shows any other GL renderer.

- Windows: download a `mesa*-release-msvc.7z` from
  [mesa-dist-win](https://github.com/pal1000/mesa-dist-win/releases) and pass its `x64` folder as
  `-DOMF_TEST_MESA_DIR=...`. Each test runs a private copy of `openomf.exe` next to Mesa's `opengl32.dll`.
- Linux: install Mesa and configure with `-DOMF_SCREENSHOT_TESTS=ON` (checked with Mesa 26.2.4). The tests set
  `LIBGL_ALWAYS_SOFTWARE=1` and `GALLIUM_DRIVER=llvmpipe`; on a headless machine run them under `xvfb-run`.

```
$ ctest -C Debug -j 8 --output-on-failure      # everything
$ ctest -C Debug -L rec                         # REC replays only
$ ctest -C Debug -L shot                        # golden screenshots only
$ ctest -C Debug -L rec-hd                      # REC replays with the placeholder HD pack
$ ctest -C Debug -L "^hd$"                      # HD pack tooling
```

When a screenshot differs, the test prints the number of differing pixels and their region, and writes
`diff-<image>.png` (differences in red) next to the capture in `<build>/rectest-work/<config>/shot.<NAME>/shots/`.

A state trace mismatch means the simulation changed; a presentation events mismatch means the renderer receives
something else. If the change is intended, regenerate the goldens and
commit them together with the change:

```
$ cmake -E env OMF_UPDATE_GOLDENS=1 ctest -C Debug -L "rec|soak"
$ cmake -E env OMF_UPDATE_GOLDENS=1 ctest -C Debug -L shot     # after an intended visual change
```

The screenshot tests switch the HD effects (particles, screen shake v2, lighting, soft shadows, bloom, parallax, arena
ambience) off unless a test asks for them. The `light` tests and the lit run of `tour.scenes` use the 2× placeholder
pack with normal maps (`hdtool placeholder ... --normals`). See `docs/hd-remaster/19-phase8-results.md`. The `arena`
tests and the arena run of `tour.scenes` also use its parallax layers (`--parallax`), and the `hazard` tests check
that hazard hits happen where hazards are drawn. See `docs/hd-remaster/20-phase9-results.md`.

The screenshot tests also select the classic HUD (`--hud=classic`) unless a test asks for the HD HUD
(`--hud=hd`). The `shot-hud` tests draw it, with the test theme of the placeholder pack (`hdtool placeholder ...
--hud`) and without a pack. All REC and rollback tests run with `--hud-check`, which compares what the HUD shows with
the game state every tick and between ticks. See `docs/hd-remaster/21-phase10-results.md`.

`hdtool.art-pilot` runs the art pipeline for Jaguar with a pretend delivery (`hdtool mock`): the kit,
`validate --asset`, five kinds of broken art that must fail, and `pack --partial --update` into a copy of the 2× pack.
The `shot-viewer` tests take screenshots of the HD art viewer (`--viewer`). See
`docs/hd-remaster/22-phase11-results.md`.

`run_rectests.sh` still works on Linux and macOS; it checks REC assertions only.

### Windows release (HD remaster)

`packaging/windows/build-release.ps1` turns a Release build into a portable ZIP and an Inno Setup installer, and
`packaging/windows/test-install.ps1` installs, plays, checks and uninstalls them. Configure with
`-DOMF_HD_EDITION=<name>` (e.g. `hd.1`) to name the build. The workflow `.github/workflows/hd-release.yml` does all of
it on GitHub. See `docs/hd-remaster/18-phase12-results.md`.

### PSP

For PSP-specific build, packaging, and local testing instructions, see [PSP.md](PSP.md).

## Data Files

OpenOMF loads the original data files from the original OMF:2097 game.
Since One Must Fall 2097 is freeware, the files are obtainable for free from
[www.omf2097.com](https://www.omf2097.com/pub/files/omf/openomf-assets.zip).

For resource directory structure, see [PATHS.md](PATHS.md).
