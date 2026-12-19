# Registers the REC replay regression tests with CTest (the portable counterpart of run_rectests.sh).
#
# Every rectests/*.REC becomes a test "rec.<NAME>" that plays the recording headless and fails on any
# REC assertion. When rectests/traces/<NAME>.trace exists, the per-tick simulation state trace
# (--state-trace) must also match it exactly, and so must the events and HUD values that the renderer receives
# (--presentation-trace, rectests/presentation/<NAME>.events).
#
# Game data: set OMF_TEST_ASSETS to openomf-assets.zip (or to a folder holding the OMF2097 files) and
# the data is unpacked into <build>/resources at configure time. Without game data no REC test is added.
#
# Regenerate goldens after an intentional simulation change:
#   cmake -E env OMF_UPDATE_GOLDENS=1 ctest -C Debug -L rec
#
# The tests run headless through the NULL renderer and audio backend, which test-enabled builds
# (USE_TESTS=ON) include in every configuration, so Debug and Release are both checked against the same goldens.

set(OMF_TEST_ASSETS "" CACHE FILEPATH "openomf-assets.zip or a folder with the OMF2097 data files, for REC tests")

set(_omf_resources "${CMAKE_BINARY_DIR}/resources")
if(OMF_TEST_ASSETS AND NOT EXISTS "${_omf_resources}/FIGHTR0.AF")
    if(NOT IS_DIRECTORY "${OMF_TEST_ASSETS}" AND CMAKE_VERSION VERSION_LESS 3.18)
        message(FATAL_ERROR "Unpacking OMF_TEST_ASSETS needs CMake 3.18+; point it at an unpacked folder instead")
    endif()
    if(IS_DIRECTORY "${OMF_TEST_ASSETS}")
        file(GLOB _omf_data LIST_DIRECTORIES OFF "${OMF_TEST_ASSETS}/*")
    else()
        set(_omf_unpack "${CMAKE_BINARY_DIR}/omf-assets-unpacked")
        file(ARCHIVE_EXTRACT INPUT "${OMF_TEST_ASSETS}" DESTINATION "${_omf_unpack}")
        file(GLOB_RECURSE _omf_data LIST_DIRECTORIES OFF "${_omf_unpack}/*")
    endif()
    file(COPY ${_omf_data} DESTINATION "${_omf_resources}")
endif()

if(NOT EXISTS "${_omf_resources}/FIGHTR0.AF")
    message(STATUS "Development: REC tests are disabled (set OMF_TEST_ASSETS to the OMF 2097 game data)")
    return()
endif()

# Descriptions are kept in one place: the table in run_rectests.sh.
file(STRINGS "${CMAKE_SOURCE_DIR}/run_rectests.sh" _rec_desc_lines REGEX "^[ \t]+\\[\"[^\"]+\"\\]=\"")
foreach(_line ${_rec_desc_lines})
    if(_line MATCHES "\\[\"([^\"]+)\"\\]=\"([^\"]*)\"")
        set("_rec_desc_${CMAKE_MATCH_1}" "${CMAKE_MATCH_2}")
    endif()
endforeach()

# Each REC also runs as "rec-hd.<NAME>" with a placeholder HD sprite pack installed as a mod: every HAR and arena
# frame replaced by a 4x copy with a border (tools/hdplaceholder). Replacement art is only drawn, never used for
# collision, so these runs must match the same goldens.
set(_hd_pack_tests OFF)
if(USE_LIBPNG AND USE_ZIP)
    set(_hd_pack_tests ON)
    add_executable(hdplaceholder tools/hdplaceholder/main.c)
    target_link_libraries(hdplaceholder PRIVATE ${CORELIBS} openomf::zip openomf::SDL2main)
    set(_hd_pack "${CMAKE_BINARY_DIR}/hd-placeholder-4x-$<CONFIG>.zip")
    add_test(NAME "hdpack.build" COMMAND hdplaceholder "${_omf_resources}" "${_hd_pack}" 4)
    set_tests_properties("hdpack.build" PROPERTIES LABELS "rec-hd" FIXTURES_SETUP hdpack TIMEOUT 600)
endif()

# HD pack tooling (docs/hd-remaster/13-phase3-results.md): frame inventory, artist export, placeholder pack in the HD
# pack format, and the validator. The exit gate of Phase 3 is hdtool.validate: every original frame covered.
if(USE_LIBPNG AND USE_CONFUSE)
    add_executable(hdtool tools/hdtool/main.c tools/hdtool/inventory.c tools/hdtool/remaster.c tools/hdtool/facets.c)
    target_link_libraries(hdtool PRIVATE ${CORELIBS} openomf::png openomf::confuse openomf::SDL2main)
    set(_hd_out "${CMAKE_BINARY_DIR}/hd-$<CONFIG>")
    add_test(NAME "hdtool.inventory" COMMAND hdtool inventory "${_omf_resources}" "${_hd_out}/inventory.tsv")
    add_test(NAME "hdtool.check-keys" COMMAND hdtool check-keys "${_omf_resources}")
    add_test(NAME "hdtool.export" COMMAND hdtool export "${_omf_resources}" "${_hd_out}/export")
    add_test(NAME "hdtool.placeholder" COMMAND hdtool placeholder "${_omf_resources}" "${_hd_out}/placeholder-4x" 4)
    add_test(NAME "hdtool.validate" COMMAND hdtool validate "${_omf_resources}" "${_hd_out}/placeholder-4x"
                                             "${_hd_out}/placeholder-4x-report.txt")
    add_test(NAME "hdtool.pack" COMMAND hdtool pack "${_omf_resources}" "${_hd_out}/placeholder-4x" "${_hd_out}/atlas-4x"
                                         ARENA0 FIGHTR3)
    set_tests_properties("hdtool.pack" PROPERTIES FIXTURES_REQUIRED hdtool_pack)
    set_tests_properties("hdtool.inventory" "hdtool.check-keys" "hdtool.export" "hdtool.pack" "hdtool.placeholder" "hdtool.validate"
                         PROPERTIES LABELS "hd" TIMEOUT 900)
    set_tests_properties("hdtool.placeholder" PROPERTIES FIXTURES_SETUP hdtool_pack)
    set_tests_properties("hdtool.validate" PROPERTIES FIXTURES_REQUIRED hdtool_pack)

    # A compiled pack of every game file at 2x for the HD renderer tests (docs/hd-remaster/14-phase4-results.md), with
    # normal maps from the shape of the art for the lighting tests (docs/hd-remaster/19-phase8-results.md), and
    # the arena backgrounds cut into parallax layers (docs/hd-remaster/20-phase9-results.md), and a HUD theme
    # (docs/hd-remaster/21-phase10-results.md).
    add_test(NAME "hdtool.placeholder-2x" COMMAND hdtool placeholder "${_omf_resources}" "${_hd_out}/placeholder-2x" 2
                                                   --normals --parallax --hud)
    add_test(NAME "hdtool.validate-2x" COMMAND hdtool validate "${_omf_resources}" "${_hd_out}/placeholder-2x"
                                                "${_hd_out}/placeholder-2x-report.txt")
    add_test(NAME "hdtool.pack-all" COMMAND hdtool pack "${_omf_resources}" "${_hd_out}/placeholder-2x" "${_hd_out}/atlas-2x")
    set_tests_properties("hdtool.placeholder-2x" PROPERTIES LABELS "hd" TIMEOUT 900 FIXTURES_SETUP hd_art_2x)
    set_tests_properties("hdtool.validate-2x" PROPERTIES LABELS "hd" TIMEOUT 900 FIXTURES_REQUIRED hd_art_2x)
    set_tests_properties("hdtool.pack-all" PROPERTIES LABELS "hd" TIMEOUT 900 FIXTURES_REQUIRED hd_art_2x
                                                     FIXTURES_SETUP hd_pack_2x)

    # The art pipeline for one HAR with a pretend delivery: kit, validate --asset, five kinds of broken art, and
    # pack --partial --update (docs/hd-remaster/22-phase11-results.md).
    # Automatic HD art of one scene and one HAR: every frame covered, no errors
    add_test(NAME "hdtool.remaster" COMMAND hdtool remaster "${_omf_resources}" "${_hd_out}/remaster" 2 ARENA0 FIGHTR0)
    add_test(NAME "hdtool.validate-remaster" COMMAND hdtool validate "${_omf_resources}" "${_hd_out}/remaster"
                                                     "${_hd_out}/remaster-report.txt" --asset ARENA0)
    add_test(NAME "hdtool.validate-remaster-har"
             COMMAND hdtool validate "${_omf_resources}" "${_hd_out}/remaster" "${_hd_out}/remaster-har-report.txt"
                     --asset FIGHTR0)
    set_tests_properties("hdtool.remaster" PROPERTIES LABELS "hd" TIMEOUT 300 FIXTURES_SETUP hd_remaster)
    set_tests_properties("hdtool.validate-remaster" "hdtool.validate-remaster-har" PROPERTIES LABELS "hd" TIMEOUT 300 FIXTURES_REQUIRED hd_remaster)
    add_test(NAME "hdtool.art-pilot"
        COMMAND ${CMAKE_COMMAND}
            "-DHDTOOL=$<TARGET_FILE:hdtool>"
            "-DRESOURCE_DIR=${_omf_resources}"
            "-DATLAS=${_hd_out}/atlas-2x"
            "-DWORK_DIR=${_hd_out}/art-pilot"
            -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunArtPilotTest.cmake")
    set_tests_properties("hdtool.art-pilot" PROPERTIES LABELS "hd" TIMEOUT 900 FIXTURES_REQUIRED hd_pack_2x
                                                       FIXTURES_SETUP art_pilot)
endif()

file(GLOB _rec_files LIST_DIRECTORIES OFF CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/rectests/*.REC")
set(_rec_count 0)
foreach(_rec ${_rec_files})
    get_filename_component(_rec_file "${_rec}" NAME)
    get_filename_component(_rec_name "${_rec}" NAME_WE)
    if(DEFINED "_rec_desc_${_rec_file}")
        set(_desc "${_rec_desc_${_rec_file}}")
    else()
        set(_desc "No description provided.")
    endif()
    set(_expect_fail OFF)
    if(_rec_name STREQUAL "SHOULDFAIL")
        set(_expect_fail ON)
    endif()
    add_test(NAME "rec.${_rec_name}"
        COMMAND ${CMAKE_COMMAND}
            "-DOPENOMF=$<TARGET_FILE:openomf>"
            "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
            "-DREC=${_rec}"
            "-DDESCRIPTION=${_desc}"
            "-DGOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_rec_name}.trace"
            "-DPRESENTATION_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/presentation/${_rec_name}.events"
            "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/${_rec_name}"
            "-DEXPECT_FAIL=${_expect_fail}"
            "-DHUD_CHECK=ON"
            -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunRecTest.cmake")
    set_tests_properties("rec.${_rec_name}" PROPERTIES LABELS "rec" TIMEOUT 300)
    if(_hd_pack_tests AND NOT _expect_fail)
        add_test(NAME "rec-hd.${_rec_name}"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DREC=${_rec}"
                "-DDESCRIPTION=${_desc}"
                "-DGOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_rec_name}.trace"
                "-DPRESENTATION_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/presentation/${_rec_name}.events"
                "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/hd.${_rec_name}"
                "-DEXPECT_FAIL=OFF"
                "-DMOD_PACK=${_hd_pack}"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunRecTest.cmake")
        set_tests_properties("rec-hd.${_rec_name}" PROPERTIES LABELS "rec-hd" TIMEOUT 300 FIXTURES_REQUIRED hdpack)
    endif()
    if(NOT _expect_fail)
        # Going back in time and running the ticks again (as netplay does) changes nothing, and shows each effect once
        add_test(NAME "rollback.${_rec_name}"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DREC=${_rec}"
                "-DDESCRIPTION=${_desc}"
                "-DGOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_rec_name}.trace"
                "-DPRESENTATION_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/presentation/${_rec_name}.events"
                "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/rollback.${_rec_name}"
                "-DEXPECT_FAIL=OFF"
                "-DROLLBACK=7"
                "-DHUD_CHECK=ON"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunRecTest.cmake")
        set_tests_properties("rollback.${_rec_name}" PROPERTIES LABELS "rollback" TIMEOUT 300)
    endif()
    math(EXPR _rec_count "${_rec_count} + 1")
endforeach()

# Hazards (docs/hd-remaster/20-phase9-results.md): in the RECs with arena hazards, every hazard hit happens where a
# hazard is drawn, in that tick or the one before, so their glow is where and when they hit. Only OWN_GOAL hits with
# one; in the others they fly by.
foreach(_entry "OWN_GOAL 1" "POWERPLANT-WALL-SPLAT 0" "THROW_INTERRUPT 0")
    string(REPLACE " " ";" _parts "${_entry}")
    list(GET _parts 0 _name)
    list(GET _parts 1 _least_hits)
    add_test(NAME "hazard.${_name}"
        COMMAND ${CMAKE_COMMAND}
            "-DOPENOMF=$<TARGET_FILE:openomf>"
            "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
            "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_name}.REC"
            "-DDESCRIPTION=Hazard visuals of ${_name}"
            "-DGOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_name}.trace"
            "-DPRESENTATION_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/presentation/${_name}.events"
            "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/hazard.${_name}"
            "-DEXPECT_FAIL=OFF"
            "-DHAZARD_CHECK=${_least_hits}"
            -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunRecTest.cmake")
    set_tests_properties("hazard.${_name}" PROPERTIES LABELS "hazard" TIMEOUT 300)
endforeach()

# AI-vs-AI determinism soak: seeded demo matches, played twice, compared with each other and a golden.
set(OMF_SOAK_MATCHES 5 CACHE STRING "Number of AI-vs-AI matches in the soak.demo determinism test")
add_test(NAME "soak.demo"
    COMMAND ${CMAKE_COMMAND}
        "-DOPENOMF=$<TARGET_FILE:openomf>"
        "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
        "-DMATCHES=${OMF_SOAK_MATCHES}"
        "-DSEED=2097"
        "-DGOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/soak-demo-${OMF_SOAK_MATCHES}.trace"
        "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/soak.demo"
        -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunSoakTest.cmake")
set_tests_properties("soak.demo" PROPERTIES LABELS "soak" TIMEOUT 900)

# Every HAR against every HAR, from both sides: one test per player 1 HAR, 11 opponents each (121 matches).
set(_soak_hars jaguar shadow thorn pyros electra katana shredder flail gargoyle chronos nova) # by HAR id
set(_har_id 0)
foreach(_har ${_soak_hars})
    math(EXPR _seed "3000 + ${_har_id}")
    add_test(NAME "soak.${_har}"
        COMMAND ${CMAKE_COMMAND}
            "-DOPENOMF=$<TARGET_FILE:openomf>"
            "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
            "-DMATCHES=11"
            "-DSEED=${_seed}"
            "-DHAR=${_har_id}"
            "-DSAMPLED=ON"
            "-DGOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/soak-${_har}.trace"
            "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/soak.${_har}"
            -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunSoakTest.cmake")
    set_tests_properties("soak.${_har}" PROPERTIES LABELS "soak" TIMEOUT 900)
    math(EXPR _har_id "${_har_id} + 1")
endforeach()

message(STATUS "Development: ${_rec_count} REC tests and 12 soak tests are enabled")

# Golden screenshots of the classic renderer (OpenGL3 on Mesa llvmpipe). On Windows, point OMF_TEST_MESA_DIR at a
# folder with Mesa's opengl32.dll and libgallium_wgl.dll (e.g. the x64 folder of mesa-dist-win). Elsewhere, enable
# OMF_SCREENSHOT_TESTS where Mesa is the system GL (headless Linux: run under Xvfb).
set(OMF_TEST_MESA_DIR "" CACHE PATH "Windows: folder with Mesa's opengl32.dll and libgallium_wgl.dll")
option(OMF_SCREENSHOT_TESTS "Register golden screenshot tests (needs Mesa llvmpipe)" OFF)
if(OMF_TEST_MESA_DIR AND NOT EXISTS "${OMF_TEST_MESA_DIR}/libgallium_wgl.dll")
    message(FATAL_ERROR "OMF_TEST_MESA_DIR has no libgallium_wgl.dll: ${OMF_TEST_MESA_DIR}")
endif()
if((OMF_TEST_MESA_DIR OR OMF_SCREENSHOT_TESTS) AND "opengl3" IN_LIST OMF_VIDEO_RENDERERS AND USE_LIBPNG)
    add_executable(imgdiff tools/imgdiff/main.c)
    target_link_libraries(imgdiff PRIVATE openomf::png)

    # REC name, then arena ticks to capture: about 25%, 50%, 75% and 97% of the recording's traced ticks.
    # Chosen to cover all arenas that have RECs (0, 2, 3, 4), hazards, Kreissack and every HAR with a REC
    # (no REC uses Thorn or Shredder).
    set(_shot_recs
        "AIR-HIT 100 199 299 386"                  # Stadium, Jaguar vs Electra, air hits
        "STASIS-FREEZES 45 90 135 175"             # Chronos stasis effect
        "SHADOW-GRAB 124 249 373 482"              # Shadow grab, translucent shadow copies
        "PYROS_DESTRUCT 92 185 277 358"            # Pyros flames, destruction sequence, scrap
        "NOVA-GRENADE 33 66 99 128"                # Nova projectiles
        "DIVING-CLAW 60 120 180 233"               # Gargoyle
        "KREISSACK 131 262 393 508"                # Kreissack, custom defeat animation
        "KATANA_WINPOSE 68 136 203 263"            # Katana, win pose
        "FLAIL_DESTRUCT 93 186 278 360"            # Flail destruction sequence
        "POWERPLANT-WALL-SPLAT 112 224 336 435"    # Power Plant arena with hazards, wall splat
        "OWN_GOAL 364 728 1092 1412"               # Fire Pit arena, fireball hazard
        "THROW_INTERRUPT 149 298 447 578")         # Desert arena with hazards
    foreach(_entry ${_shot_recs})
        string(REPLACE " " ";" _parts "${_entry}")
        list(POP_FRONT _parts _name)
        add_test(NAME "shot.${_name}"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_name}.REC"
                "-DTICKS=${_parts}"
                "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots/${_name}"
                "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_name}.trace"
                "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot.${_name}"
                "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
        set_tests_properties("shot.${_name}" PROPERTIES LABELS "shot" TIMEOUT 300)

        # Original+: the HD renderer without a pack must draw exactly the Original images.
        add_test(NAME "shot-plus.${_name}"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_name}.REC"
                "-DTICKS=${_parts}"
                "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots/${_name}"
                "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_name}.trace"
                "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-plus.${_name}"
                "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                "-DRENDERER=OpenGL3-HD"
                "-DGAME_ARGS=--hd-pack=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-plus.${_name}/no-pack"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
        set_tests_properties("shot-plus.${_name}" PROPERTIES LABELS "shot" TIMEOUT 300)

        # Widescreen (docs/hd-remaster/15-phase5-results.md): Original+ in a 16:9 window. The playfield is clipped to
        # 320x200, the background mirrored beside it, the HUD at the edges. Golden 16:9 images, unchanged trace.
        set(_wide_work "${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-wide.${_name}")
        add_test(NAME "shot-wide.${_name}"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_name}.REC"
                "-DTICKS=${_parts}"
                "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-wide/${_name}"
                "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_name}.trace"
                "-DWORK_DIR=${_wide_work}"
                "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                "-DRENDERER=OpenGL3-HD"
                "-DGAME_ARGS=--hd-pack=${_wide_work}/no-pack$<SEMICOLON>--widescreen$<SEMICOLON>--window=640x360"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
        set_tests_properties("shot-wide.${_name}" PROPERTIES LABELS "shot;wide" TIMEOUT 300)

        # Snapshot interpolation (docs/hd-remaster/16-phase6-results.md): Original+ with each capture drawn halfway
        # between the tick before and the captured tick. At least one capture must differ from the Original image,
        # and the trace stays the same. With interpolation at 1 (every other test) the images are the Original ones.
        # In three RECs nothing moves at the captured ticks (a frozen HAR, a grab, a win pose): no difference there.
        set(_interp_other "${CMAKE_SOURCE_DIR}/rectests/screenshots/${_name}")
        if(_name MATCHES "^(STASIS-FREEZES|SHADOW-GRAB|KATANA_WINPOSE)\$")
            set(_interp_other "")
        endif()
        set(_interp_work "${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-interp.${_name}")
        add_test(NAME "shot-interp.${_name}"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_name}.REC"
                "-DTICKS=${_parts}"
                "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-interp/${_name}"
                "-DDIFFERENT_FROM=${_interp_other}"
                "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_name}.trace"
                "-DWORK_DIR=${_interp_work}"
                "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                "-DRENDERER=OpenGL3-HD"
                "-DGAME_ARGS=--hd-pack=${_interp_work}/no-pack$<SEMICOLON>--screenshot-alpha=0.5"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
        set_tests_properties("shot-interp.${_name}" PROPERTIES LABELS "shot;interp" TIMEOUT 300)
    endforeach()

    # The SMOOTH MOTION switch: with --no-interpolation the same half-tick captures are the Original images.
    list(GET _shot_recs 0 _entry)
    string(REPLACE " " ";" _parts "${_entry}")
    list(POP_FRONT _parts _name)
    set(_interp_work "${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-interp-off.${_name}")
    add_test(NAME "shot-interp-off.${_name}"
        COMMAND ${CMAKE_COMMAND}
            "-DOPENOMF=$<TARGET_FILE:openomf>"
            "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
            "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
            "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_name}.REC"
            "-DTICKS=${_parts}"
            "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots/${_name}"
            "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_name}.trace"
            "-DWORK_DIR=${_interp_work}"
            "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
            "-DRENDERER=OpenGL3-HD"
            "-DGAME_ARGS=--hd-pack=${_interp_work}/no-pack$<SEMICOLON>--screenshot-alpha=0.5$<SEMICOLON>--no-interpolation"
            -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
    set_tests_properties("shot-interp-off.${_name}" PROPERTIES LABELS "shot;interp" TIMEOUT 300)

    # HD effects (docs/hd-remaster/17-phase7-results.md): Original+ with particles and smooth screen shake, captured
    # halfway between two ticks a few ticks after hits, blocks, landings, wall slams, scrap and a destruction.
    # PYROS_DESTRUCT uses "replace": the original sparks and scrap are hidden. The trace stays the same.
    set(_fx_recs
        "AIR-HIT on 126 149 372 378"                     # hits, a landing, the final hit
        "BLOCK_DIR on 175 201 213 238"                   # blocked attacks
        "POWERPLANT-WALL-SPLAT on 127 135 348 352"       # wall slams, screen shake
        "NOVA-GRENADE on 127 128 129 130"                # a projectile hit
        "PYROS_DESTRUCT replace 105 113 139 240")        # hit and defeat, landing, scrap, destruction
    foreach(_entry ${_fx_recs})
        string(REPLACE " " ";" _parts "${_entry}")
        list(POP_FRONT _parts _name _particles)
        set(_fx_work "${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-fx.${_name}")
        add_test(NAME "shot-fx.${_name}"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_name}.REC"
                "-DTICKS=${_parts}"
                "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-fx/${_name}"
                "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_name}.trace"
                "-DWORK_DIR=${_fx_work}"
                "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                "-DRENDERER=OpenGL3-HD"
                "-DGAME_ARGS=--hd-pack=${_fx_work}/no-pack$<SEMICOLON>--screenshot-alpha=0.5$<SEMICOLON>--particles=${_particles}$<SEMICOLON>--shake=smooth"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
        set_tests_properties("shot-fx.${_name}" PROPERTIES LABELS "shot;fx" TIMEOUT 300)
    endforeach()

    # HD mode with the placeholder pack of every game file: golden HD images, and every scene in all three modes.
    if(TARGET hdtool)
        set(_hd_shot_recs
            "PYROS_DESTRUCT 92 185 277 358"     # Pyros against Electra: colormasks of both players, flames, shadows
            "STASIS-FREEZES 45 90 135 175")     # Chronos stasis: remapped (frozen) HAR
        foreach(_entry ${_hd_shot_recs})
            string(REPLACE " " ";" _parts "${_entry}")
            list(POP_FRONT _parts _name)
            add_test(NAME "shot-hd.${_name}"
                COMMAND ${CMAKE_COMMAND}
                    "-DOPENOMF=$<TARGET_FILE:openomf>"
                    "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                    "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                    "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_name}.REC"
                    "-DTICKS=${_parts}"
                    "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-hd/${_name}"
                    "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_name}.trace"
                    "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-hd.${_name}"
                    "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                    "-DRENDERER=OpenGL3-HD"
                    "-DGAME_ARGS=--hd-pack=${CMAKE_BINARY_DIR}/hd-$<CONFIG>/atlas-2x"
                    -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
            set_tests_properties("shot-hd.${_name}" PROPERTIES LABELS "shot;hd" TIMEOUT 600
                                                           FIXTURES_REQUIRED hd_pack_2x)
        endforeach()
        add_test(NAME "tour.scenes"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/tour.scenes"
                "-DHD_PACK=${CMAKE_BINARY_DIR}/hd-$<CONFIG>/atlas-2x"
                "-DHD_GOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-hd/tour"
                "-DWIDE_GOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-wide/tour"
                "-DLIGHT_GOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-light/tour"
                "-DARENA_GOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-arena/tour"
                "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunSceneTour.cmake")
        set_tests_properties("tour.scenes" PROPERTIES LABELS "shot;hd" TIMEOUT 900 FIXTURES_REQUIRED hd_pack_2x)

        # Lighting, soft shadows and bloom (docs/hd-remaster/19-phase8-results.md): the placeholder pack with its normal
        # maps, particles and everything on, one REC per arena that has one, captured halfway between two ticks
        # around hits, hazards and a destruction. The trace stays the same.
        set(_light_recs
            "AIR-HIT 126 149 372 378"                  # Stadium: hits, a landing
            "PYROS_DESTRUCT 105 113 139 240"           # Stadium: defeat, scrap, destruction
            "POWERPLANT-WALL-SPLAT 127 135 348 352"    # Power Plant: wall slams, flickering blue light
            "OWN_GOAL 364 728 1092 1412"               # Fire Pit: warm light from below, fireball
            "THROW_INTERRUPT 149 298 447 578")         # Desert: low sun
        foreach(_entry ${_light_recs})
            string(REPLACE " " ";" _parts "${_entry}")
            list(POP_FRONT _parts _name)
            add_test(NAME "shot-light.${_name}"
                COMMAND ${CMAKE_COMMAND}
                    "-DOPENOMF=$<TARGET_FILE:openomf>"
                    "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                    "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                    "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_name}.REC"
                    "-DTICKS=${_parts}"
                    "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-light/${_name}"
                    "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_name}.trace"
                    "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-light.${_name}"
                    "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                    "-DRENDERER=OpenGL3-HD"
                    "-DGAME_ARGS=--hd-pack=${CMAKE_BINARY_DIR}/hd-$<CONFIG>/atlas-2x$<SEMICOLON>--screenshot-alpha=0.5$<SEMICOLON>--particles=on$<SEMICOLON>--shake=smooth$<SEMICOLON>--lighting=on$<SEMICOLON>--shadows=soft$<SEMICOLON>--bloom=low"
                    -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
            set_tests_properties("shot-light.${_name}" PROPERTIES LABELS "shot;hd;light" TIMEOUT 600
                                                              FIXTURES_REQUIRED hd_pack_2x)
        endforeach()

        # Parallax and arena ambience (docs/hd-remaster/20-phase9-results.md): the lighting tests again with the
        # backgrounds drawn as the pack's parallax layers and the ambience at HIGH; each must differ from its lighting
        # images somewhere, and the trace stays the same. Once more in a widescreen view, where the layers are also
        # mirrored beside the playfield.
        foreach(_entry ${_light_recs} "POWERPLANT-WALL-SPLAT-wide 127 135 348 352")
            string(REPLACE " " ";" _parts "${_entry}")
            list(POP_FRONT _parts _name)
            set(_rec_name "${_name}")
            set(_arena_args "--parallax=on$<SEMICOLON>--ambient=high")
            set(_different "-DDIFFERENT_FROM=${CMAKE_SOURCE_DIR}/rectests/screenshots-light/${_name}")
            if(_name MATCHES "-wide$")
                string(REGEX REPLACE "-wide$" "" _rec_name "${_name}")
                set(_arena_args "${_arena_args}$<SEMICOLON>--widescreen")
                set(_different "-DDIFFERENT_FROM=")
            endif()
            add_test(NAME "shot-arena.${_name}"
                COMMAND ${CMAKE_COMMAND}
                    "-DOPENOMF=$<TARGET_FILE:openomf>"
                    "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                    "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                    "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_rec_name}.REC"
                    "-DTICKS=${_parts}"
                    "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-arena/${_name}"
                    "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_rec_name}.trace"
                    "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-arena.${_name}"
                    "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                    "-DRENDERER=OpenGL3-HD"
                    "${_different}"
                    "-DGAME_ARGS=--hd-pack=${CMAKE_BINARY_DIR}/hd-$<CONFIG>/atlas-2x$<SEMICOLON>--screenshot-alpha=0.5$<SEMICOLON>--particles=on$<SEMICOLON>--shake=smooth$<SEMICOLON>--lighting=on$<SEMICOLON>--shadows=soft$<SEMICOLON>--bloom=low$<SEMICOLON>${_arena_args}"
                    -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
            set_tests_properties("shot-arena.${_name}" PROPERTIES LABELS "shot;hd;arena" TIMEOUT 600
                                                              FIXTURES_REQUIRED hd_pack_2x)
        endforeach()
    endif()

    # The HD HUD (docs/hd-remaster/21-phase10-results.md): the parallax and ambience tests again with the HUD drawn by
    # the HD renderer in the pack's HUD theme; each must differ from its image without it. Then Original+ (no pack):
    # the HUD in the game's own colours, in 4:3 and in a 21:9 window, where it sits at the edges of the view.
    if(TARGET hdtool)
        foreach(_entry ${_light_recs} "POWERPLANT-WALL-SPLAT-wide 127 135 348 352")
            string(REPLACE " " ";" _parts "${_entry}")
            list(POP_FRONT _parts _name)
            set(_rec_name "${_name}")
            set(_hud_args "--parallax=on$<SEMICOLON>--ambient=high$<SEMICOLON>--hud=hd")
            if(_name MATCHES "-wide$")
                string(REGEX REPLACE "-wide$" "" _rec_name "${_name}")
                set(_hud_args "${_hud_args}$<SEMICOLON>--widescreen")
            endif()
            add_test(NAME "shot-hud.${_name}"
                COMMAND ${CMAKE_COMMAND}
                    "-DOPENOMF=$<TARGET_FILE:openomf>"
                    "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                    "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                    "-DREC=${CMAKE_SOURCE_DIR}/rectests/${_rec_name}.REC"
                    "-DTICKS=${_parts}"
                    "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-hud/${_name}"
                    "-DDIFFERENT_FROM=${CMAKE_SOURCE_DIR}/rectests/screenshots-arena/${_name}"
                    "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/${_rec_name}.trace"
                    "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-hud.${_name}"
                    "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                    "-DRENDERER=OpenGL3-HD"
                    "-DGAME_ARGS=--hd-pack=${CMAKE_BINARY_DIR}/hd-$<CONFIG>/atlas-2x$<SEMICOLON>--screenshot-alpha=0.5$<SEMICOLON>--particles=on$<SEMICOLON>--shake=smooth$<SEMICOLON>--lighting=on$<SEMICOLON>--shadows=soft$<SEMICOLON>--bloom=low$<SEMICOLON>${_hud_args}"
                    -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
            set_tests_properties("shot-hud.${_name}" PROPERTIES LABELS "shot;hd;hud" TIMEOUT 600
                                                            FIXTURES_REQUIRED hd_pack_2x)
        endforeach()
    endif()
    # The 4:3 one must differ from the Original images (the classic HUD) of the same ticks.
    foreach(_entry "AIR-HIT-original --window=640x400" "AIR-HIT-21x9 --widescreen$<SEMICOLON>--window=840x360")
        string(REPLACE " " ";" _parts "${_entry}")
        list(GET _parts 0 _name)
        list(GET _parts 1 _window_args)
        set(_hud_work "${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-hud.${_name}")
        set(_different "-DDIFFERENT_FROM=")
        if(_name STREQUAL "AIR-HIT-original")
            set(_different "-DDIFFERENT_FROM=${CMAKE_SOURCE_DIR}/rectests/screenshots/AIR-HIT")
        endif()
        add_test(NAME "shot-hud.${_name}"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DREC=${CMAKE_SOURCE_DIR}/rectests/AIR-HIT.REC"
                "-DTICKS=100;199;299;386"
                "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-hud/${_name}"
                "${_different}"
                "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/AIR-HIT.trace"
                "-DWORK_DIR=${_hud_work}"
                "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                "-DRENDERER=OpenGL3-HD"
                "-DGAME_ARGS=--hd-pack=${_hud_work}/no-pack$<SEMICOLON>--hud=hd$<SEMICOLON>${_window_args}"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
        set_tests_properties("shot-hud.${_name}" PROPERTIES LABELS "shot;hud" TIMEOUT 300)
    endforeach()

    # Each switch of lighting, shadows and bloom on its own changes the picture: Original+ with the HD effects of
    # shot-fx.AIR-HIT and one more switch on must differ from those images somewhere.
    foreach(_switch "lighting=on" "shadows=soft" "bloom=high")
        string(REGEX REPLACE "=.*" "" _switch_name "${_switch}")
        set(_switch_work "${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-light-${_switch_name}.AIR-HIT")
        add_test(NAME "shot-light-${_switch_name}.AIR-HIT"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DREC=${CMAKE_SOURCE_DIR}/rectests/AIR-HIT.REC"
                "-DTICKS=126;149;372;378"
                "-DGOLDEN_DIR=${CMAKE_SOURCE_DIR}/rectests/screenshots-light/AIR-HIT-${_switch_name}"
                "-DDIFFERENT_FROM=${CMAKE_SOURCE_DIR}/rectests/screenshots-fx/AIR-HIT"
                "-DTRACE_GOLDEN=${CMAKE_SOURCE_DIR}/rectests/traces/AIR-HIT.trace"
                "-DWORK_DIR=${_switch_work}"
                "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                "-DRENDERER=OpenGL3-HD"
                "-DGAME_ARGS=--hd-pack=${_switch_work}/no-pack$<SEMICOLON>--screenshot-alpha=0.5$<SEMICOLON>--particles=on$<SEMICOLON>--shake=smooth$<SEMICOLON>--${_switch}"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunScreenshotTest.cmake")
        set_tests_properties("shot-light-${_switch_name}.AIR-HIT" PROPERTIES LABELS "shot;light" TIMEOUT 300)
    endforeach()
    if(TARGET hdtool)
        # The HD art viewer (docs/hd-remaster/22-phase11-results.md) with the placeholder pack: split view with all
        # marks, HD lit by a point light in other pilot colours, and a scene sprite.
        foreach(_entry "FIGHTR0-split FIGHTR0,move=1,frame=0,marks=oahd"
                       "FIGHTR0-lit FIGHTR0,move=9,frame=11,mode=hd,light=point,lightpos=200x120,pilot=2,marks=a"
                       "ARENA0-scene ARENA0,anim=8,frame=0,mode=hd,marks=oa")
            string(REPLACE " " ";" _parts "${_entry}")
            list(GET _parts 0 _name)
            list(GET _parts 1 _spec)
            string(REPLACE "," "$<COMMA>" _spec "${_spec}")
            add_test(NAME "shot-viewer.${_name}"
                COMMAND ${CMAKE_COMMAND}
                    "-DOPENOMF=$<TARGET_FILE:openomf>"
                    "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                    "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                    "-DHD_PACK=${CMAKE_BINARY_DIR}/hd-$<CONFIG>/atlas-2x"
                    "-DART_DIR=${CMAKE_BINARY_DIR}/hd-$<CONFIG>/placeholder-2x"
                    "-DSPEC=${_spec}"
                    "-DGOLDEN=${CMAKE_SOURCE_DIR}/rectests/screenshots-viewer/${_name}.png"
                    "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-viewer.${_name}"
                    "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                    -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunViewerShotTest.cmake")
            set_tests_properties("shot-viewer.${_name}" PROPERTIES LABELS "shot;hd;viewer" TIMEOUT 300
                                                                FIXTURES_REQUIRED "hd_pack_2x;hd_art_2x")
        endforeach()
        # The pilot's delivery with its first image drawn one pixel off: the viewer's silhouette difference and
        # anchor check
        set(_pilot "${CMAKE_BINARY_DIR}/hd-$<CONFIG>/art-pilot")
        add_test(NAME "shot-viewer.FIGHTR0-pilot"
            COMMAND ${CMAKE_COMMAND}
                "-DOPENOMF=$<TARGET_FILE:openomf>"
                "-DIMGDIFF=$<TARGET_FILE:imgdiff>"
                "-DRESOURCE_DIR=${CMAKE_BINARY_DIR}"
                "-DHD_PACK=${_pilot}/atlas"
                "-DART_DIR=${_pilot}/shift"
                "-DSPEC=FIGHTR0$<COMMA>move=1$<COMMA>frame=0$<COMMA>marks=oad"
                "-DGOLDEN=${CMAKE_SOURCE_DIR}/rectests/screenshots-viewer/FIGHTR0-pilot.png"
                "-DWORK_DIR=${CMAKE_BINARY_DIR}/rectest-work/$<CONFIG>/shot-viewer.FIGHTR0-pilot"
                "-DMESA_DIR=${OMF_TEST_MESA_DIR}"
                -P "${CMAKE_SOURCE_DIR}/cmake-scripts/RunViewerShotTest.cmake")
        set_tests_properties("shot-viewer.FIGHTR0-pilot" PROPERTIES LABELS "shot;hd;viewer" TIMEOUT 300
                                                                 FIXTURES_REQUIRED art_pilot)
    endif()
    list(LENGTH _shot_recs _shot_count)
    message(STATUS "Development: ${_shot_count} golden screenshot tests (and as many Original+, widescreen and interpolation tests), 5 HD effects tests, 8 lighting tests, 6 parallax and ambience tests, 8 HUD tests and 4 art viewer tests are enabled")
endif()
