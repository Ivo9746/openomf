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
    add_executable(hdtool tools/hdtool/main.c tools/hdtool/inventory.c)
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
    math(EXPR _rec_count "${_rec_count} + 1")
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
    endforeach()
    list(LENGTH _shot_recs _shot_count)
    message(STATUS "Development: ${_shot_count} golden screenshot tests are enabled")
endif()
