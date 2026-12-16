# 18 — Phase 12 results: Windows release

Branch `hd/phase12-release`, based on the Phase 7 branch (`93d8145e`). Phase 12 comes before Phases 8–11: a working
Windows release first, improvements from there. Built and tested on Windows 11 with MSVC 14.44 (Debug and Release) and
Mesa 26.3.1 llvmpipe for the screenshot tests.

**No gameplay change.** Phase 12 changes how the game is packaged and what a new player's settings are; nothing the
simulation reads. The state traces, presentation goldens and golden images of Phase 0–7 are unchanged. The version
string that the netplay lobby compares (`get_version_string`) is unchanged, so this build still plays online with
OpenOMF of the same version.

## Exit gate

| Requirement | Result |
|---|---|
| Silent install | `test-install.ps1` installs with `/VERYSILENT /CURRENTUSER /NOICONS` into a test folder. Runs in the release workflow (`hd-release.yml`), which installs Inno Setup itself. Inno Setup is not installed on the development machine: the installer was first built and tested by the workflow. Run 49806714605 (build `dev`, at `c979889e`): suite, packaging and the install test of installer and ZIP (with the mods) all pass. |
| The installed copy plays a REC: trace and screenshot equal the goldens | The installed `openomf.exe` plays `AIR-HIT.REC` and finds its data itself (no `OPENOMF_RESOURCE_PATH`): state trace and presentation events equal the goldens. With Mesa it then takes screenshots with the installed OpenGL3-HD renderer and its shaders, Original+ (4 images) and with the HD effects (4 images), against the same golden images as `shot-plus.AIR-HIT` and `shot-fx.AIR-HIT`. |
| Nothing written into the installation folder | Size and time of every file in the installation folder are compared before and after playing: no difference. Settings, logs and saves go to `%APPDATA%\OpenOMF` (in the test: folders under the work folder). |
| Uninstall removes the program and keeps user data | `unins000.exe /VERYSILENT`; afterwards no file is left in the installation folder. The uninstaller never deletes `%APPDATA%\OpenOMF`: Inno Setup removes only what it installed, and the game writes only there. |
| The same for the ZIP | `test-install.ps1 -Zip`: contents, REC, both screenshot sets, nothing written into the unpacked folder. Passes locally with the build `dev` (8 MB ZIP, without the mods). |
| All tests | `ctest -E soak`: 275 of 275 in Debug and in Release (unchanged count: the new unit tests are in `openomf_test_main`, now 337 of 337). First start, the fallback renderer and the user HD pack folder checked by hand with empty settings folders. |

## What a player gets

| Item | Notes |
|---|---|
| `openomf-hd-<build>-windows-x64-setup.exe` | Inno Setup 6 installer. Per user by default, no administrator rights (`%LOCALAPPDATA%\Programs\OpenOMF HD`); the first page offers "all users" too. Start menu entries (the game, the read-me, uninstall), an optional desktop icon, an entry in Windows' Apps list with an uninstaller. English and Dutch. Windows 10 or newer, x64. |
| `openomf-hd-<build>-windows-x64.zip` | Portable: an `openomf` folder, like the OpenOMF releases. Unpack anywhere and run `openomf.exe`. |
| Contents | `openomf.exe`, the shaders, `resources` with `openomf.bk`, `gamecontrollerdb.txt` and the original game data (OMF 2097 freeware, `openomf-assets.zip`), the OpenOMF music mod (`mods`, as in the OpenOMF releases), `README-HD.txt`, `README.md` and the licenses. No HD pack: the placeholder pack is for tests, and no real HD art exists yet. |
| `README-HD.txt` | Short read-me for players: what is new, first start, where the HD options are, where the files are, SmartScreen, licenses. |

**Not signed.** Without a code signing certificate Windows SmartScreen warns on the first start of a downloaded
installer ("Windows protected your PC" → More info → Run anyway). `build-release.ps1` and the workflow have no
signing step; one can be added once there is a certificate.

## What changed

| Item | Where | Notes |
|---|---|---|
| First start | `game/utils/first_run.[ch]`, `main.c`, `video.[ch]` | When there is no settings file yet and the command line names no renderer: renderer **OpenGL3-HD**, and the largest whole multiple of 640×400 that fits the usable desktop (`SDL_GetDisplayUsableBounds`, 40 rows kept for the title bar): 1280×800 on 1080p, 1920×1200 on 1440p, 3200×2000 on 4K, 640×400 on a 1366×768 laptop. Windowed, widescreen off; smooth motion, particles and smooth shake were already the defaults. Saved at once, so it happens only once. Existing settings are never changed. Tests always pass `--force-renderer`, so they never take this path. |
| Fallback renderer | `engine.c` | If OpenGL3-HD cannot start (unless it was forced), the log says so and the game starts with the classic OpenGL3 renderer, and keeps that in the settings. Checked by removing an HD shader from a copy of the game. |
| HD pack folder in the user data | `engine.c` | The HD pack is taken from `--hd-pack`, else the setting `[video] hd_pack`, else `%APPDATA%\OpenOMF\hd` if it holds an `atlas.tsv`, else the `hd` folder next to the game data. A player can put a pack in the user data: an installed game's folder may not be writable. |
| Build name | `CMakeLists.txt`, `version.[ch]` | CMake option `OMF_HD_EDITION` (default `dev`; the release workflow sets it, e.g. `hd.1`), `get_hd_edition_string()`. Shown in the window title ("OpenOMF HD hd.1 (v0.8.7-260-1a2b3c4d)": the OpenOMF version, which stays as `version.cmake` makes it), in the help line of HD OPTIONS → DONE, in the log and by `--version`. `get_version_string()` is unchanged (netplay). |
| File properties | `resources/icons/openomf_hd.rc.in` | Replaces `openomf.rc` in the build (same icon): product name "OpenOMF HD (unofficial)", file and product version, MIT license. |
| Packaging | `packaging/windows/build-release.ps1`, `openomf-hd.iss`, `README-HD.txt` | See [Building a release](#building-a-release). |
| Release test | `packaging/windows/test-install.ps1`, `RunRecTest.cmake` | `RunRecTest.cmake` accepts an empty `RESOURCE_DIR`: the game then finds its data next to its executable. |
| Release workflow | `.github/workflows/hd-release.yml` | See [Release workflow](#release-workflow). |
| Tests | `testing/test_first_run.c` | Window sizes for common desktops and edge cases, the first-start settings, the renderer names fit the setting, the build name. |

## Building a release

Locally, after a Release build (with `-DOMF_HD_EDITION=<name>` for a named build), with cmake on the PATH:

```
.\packaging\windows\build-release.ps1 -BuildDir build -AssetsZip openomf-assets.zip -OutputDir release `
    [-ModsZip openomf-mods.zip] [-HdEdition hd.1] [-NoInstaller]
.\packaging\windows\test-install.ps1 -WorkDir release-test -Installer release\openomf-hd-hd.1-windows-x64-setup.exe `
    -Zip release\openomf-hd-hd.1-windows-x64.zip [-MesaDir <mesa x64 folder> -Imgdiff build\Release\imgdiff.exe]
```

`build-release.ps1` installs the build (`cmake --install`), adds the game data, the mods and the read-me, writes the
ZIP and compiles the installer with Inno Setup 6 (`ISCC.exe` on the PATH or in its usual folders, or `-Iscc`). It
refuses when the executable's build name is not `-HdEdition`. `-NoInstaller` makes only the ZIP.

## Release workflow

`hd-release.yml` on the fork runs on Windows:

1. builds Release x64 with `OMF_HD_EDITION`,
2. runs the whole test suite (`ctest -C Release`, with the screenshot tests),
3. installs Inno Setup when the runner has none, packages, and runs `test-install.ps1` on the installer and the ZIP,
4. keeps both as an artifact of the run.

It runs on a push of a branch `hd/**` that changes `packaging/windows` or the workflow (build `dev`), by hand
(`workflow_dispatch`, any build name), and on a tag `hd.<n>` (build name = tag). Only a tag also makes a **draft**
release with both files: a draft is visible only to the repository's owner and becomes public when it is published
on GitHub. Tags `hd.*` do not start with a digit, so `version.cmake` does not take them for OpenOMF versions.

## Not done

- No HD pack downloads: there is no HD art to download yet. A pack can be put in `%APPDATA%\OpenOMF\hd` by hand.
- No code signing (needs a certificate).
- The player's GPU is not checked beyond "does OpenGL3-HD start": a slow GPU gets the HD renderer and can switch to
  OpenGL3 in VIDEO OPTIONS.

## Linux screenshots

The same push ran the regression workflow with `93d8145e` (`-ffp-contract=off` for GCC and Clang, so the compiler no
longer fuses multiply and add into one instruction, as MSVC does not either). The four Linux Release screenshot
tests that differed by 2–6 pixels (`shot-wide.PYROS_DESTRUCT`, `shot-interp.PYROS_DESTRUCT`, `shot-fx.AIR-HIT`,
`shot-fx.PYROS_DESTRUCT`) now pass: run 49806714301 is green on Windows and Linux, Debug and Release.
