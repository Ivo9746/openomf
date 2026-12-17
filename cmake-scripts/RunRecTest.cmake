# Runs one REC replay test. Invoked by CTest through RecTests.cmake:
#   cmake -DOPENOMF=<exe> -DRESOURCE_DIR=<dir> -DREC=<file.REC> -DDESCRIPTION=<text> -DGOLDEN=<file.trace>
#         -DPRESENTATION_GOLDEN=<file.events> -DWORK_DIR=<dir> -DEXPECT_FAIL=<ON|OFF> -P RunRecTest.cmake
# Set the environment variable OMF_UPDATE_GOLDENS=1 to (re)write the golden trace instead of comparing.
# With -DMOD_PACK=<zip>, that mod is installed first (the HD placeholder pack). Its art may only change what is drawn,
# so the run must still match the same goldens, which are then never rewritten.
# With -DROLLBACK=<ticks>, every <ticks> ticks of a fight the game goes back as many ticks and runs them again out of
# sight (--rollback-test). The run must still match the same goldens, every run-again state must equal the one it
# replaces, and the effects trace must show each presentation event exactly once: none missing, none twice.
# With -DHAZARD_CHECK=<least hazard hits>, every hazard hit must happen where a hazard is drawn in that tick or the
# one before (--hazard-check), so that the glow of hazards (docs/hd-remaster/20-phase9-results.md) is where and when
# they hit; the REC must show hazards, and hit with them at least that often.
# With -DHUD_CHECK=ON, every tick what the HD HUD shows must be what the game state says (--hud-check): bar fills,
# flashing, names and score texts, at the tick and between it and the tick before
# (docs/hd-remaster/21-phase10-results.md).
# With an empty RESOURCE_DIR the game finds its resources itself, next to its executable: the test of an installed copy
# (packaging/windows/test-install.ps1).

foreach(_var OPENOMF RESOURCE_DIR REC GOLDEN PRESENTATION_GOLDEN WORK_DIR)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "RunRecTest.cmake: ${_var} is not set")
    endif()
endforeach()

# Isolated state/config folders so tests never touch the user's own settings or saves.
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}/state" "${WORK_DIR}/config")
set(_log_level WARN)
if(DEFINED MOD_PACK)
    if(NOT EXISTS "${MOD_PACK}")
        message(FATAL_ERROR "Mod pack ${MOD_PACK} does not exist")
    endif()
    file(MAKE_DIRECTORY "${WORK_DIR}/state/mods")
    file(COPY "${MOD_PACK}" DESTINATION "${WORK_DIR}/state/mods")
    set(_log_level INFO) # to check below that the pack's sprites were used
endif()
set(_extra_args "")
if(DEFINED ROLLBACK)
    set(_log_level INFO) # for the rollback summary
    set(_extra_args "--rollback-test=${ROLLBACK}" --effects-trace "${WORK_DIR}/effects.trace")
endif()
if(DEFINED HAZARD_CHECK)
    set(_log_level INFO) # for the hazard check summary
    list(APPEND _extra_args --hazard-check)
endif()
if(HUD_CHECK)
    set(_log_level INFO) # for the HUD check summary
    list(APPEND _extra_args --hud-check)
endif()
include("${CMAKE_CURRENT_LIST_DIR}/NoControllers.cmake")
if(RESOURCE_DIR STREQUAL "")
    unset(ENV{OPENOMF_RESOURCE_PATH})
else()
    set(ENV{OPENOMF_RESOURCE_PATH} "${RESOURCE_DIR}")
endif()
set(ENV{OPENOMF_STATE_PATH} "${WORK_DIR}/state")
set(ENV{OPENOMF_CONFIG_PATH} "${WORK_DIR}/config")

set(_trace "${WORK_DIR}/state.trace")
set(_events "${WORK_DIR}/presentation.events")
execute_process(
    COMMAND "${OPENOMF}" --force-audio-backend=NULL --force-renderer=NULL --log-level=${_log_level} --warp --seed=1
            --state-trace "${_trace}" --presentation-trace "${_events}" ${_extra_args} --play "${REC}"
            --play-description "${DESCRIPTION}"
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE _result
    OUTPUT_VARIABLE _output
    ERROR_VARIABLE _output)

string(FIND "${_output}" "REC Assertion Failed" _assert_pos)
if(EXPECT_FAIL)
    if(_result EQUAL 0 AND _assert_pos EQUAL -1)
        message(FATAL_ERROR "${REC} was expected to fail its assertions but passed.\n${_output}")
    endif()
    message(STATUS "${REC} failed as expected")
    return()
endif()

if(NOT _result EQUAL 0 OR NOT _assert_pos EQUAL -1)
    set(_failures "")
    if(EXISTS "${WORK_DIR}/state/openomf.log")
        file(STRINGS "${WORK_DIR}/state/openomf.log" _failures REGEX "RECTEST")
        list(JOIN _failures "\n" _failures)
    endif()
    message(FATAL_ERROR "REC test failed (exit code ${_result}): ${REC}\n${DESCRIPTION}\n${_failures}\n${_output}")
endif()

if(NOT EXISTS "${_trace}")
    message(FATAL_ERROR "No state trace was written for ${REC}")
endif()

if(DEFINED MOD_PACK)
    file(STRINGS "${WORK_DIR}/state/openomf.log" _replaced REGEX "got sprite (fighters|scenes)/")
    list(LENGTH _replaced _replaced_count)
    if(_replaced_count EQUAL 0)
        message(FATAL_ERROR "The game did not use any sprite from ${MOD_PACK}; see ${WORK_DIR}/state/openomf.log")
    endif()
    message(STATUS "${_replaced_count} sprites came from ${MOD_PACK}")
endif()

# What the renderer receives: hits, blocks, landings, HUD values. Building and drawing it must not allocate memory.
file(READ "${_events}" _actual_events)
if(NOT _actual_events MATCHES "# allocations 0\n$")
    string(REGEX MATCH "# allocations [0-9]+" _allocations "${_actual_events}")
    message(FATAL_ERROR "Drawing allocated memory, or the presentation trace is incomplete: '${_allocations}' in ${_events}")
endif()

if(DEFINED ROLLBACK)
    file(STRINGS "${WORK_DIR}/state/openomf.log" _summary REGEX "Rollback test: ")
    if(NOT _summary MATCHES "Rollback test: ([0-9]+) rollbacks, [0-9]+ ticks run again, ([0-9]+) mismatches")
        message(FATAL_ERROR "No rollback test summary in ${WORK_DIR}/state/openomf.log")
    endif()
    set(_rollbacks ${CMAKE_MATCH_1})
    set(_mismatches ${CMAKE_MATCH_2})
    if(NOT _mismatches EQUAL 0)
        file(STRINGS "${WORK_DIR}/state/openomf.log" _errors REGEX "Rollback test: ticks")
        list(JOIN _errors "\n" _errors)
        message(FATAL_ERROR "Ticks ran differently after going back in time:\n${_errors}")
    endif()
    if(_rollbacks EQUAL 0)
        message(FATAL_ERROR "The rollback test never went back in time in ${REC}")
    endif()
endif()

if(DEFINED HAZARD_CHECK)
    file(STRINGS "${WORK_DIR}/state/openomf.log" _summary REGEX "Hazard check: [0-9]")
    if(NOT _summary MATCHES "Hazard check: ([0-9]+) hazard hits, ([0-9]+) where a hazard is drawn, ([0-9]+) elsewhere, hazards drawn in ([0-9]+) ticks")
        message(FATAL_ERROR "No hazard check summary in ${WORK_DIR}/state/openomf.log")
    endif()
    set(_hazard_hits ${CMAKE_MATCH_1})
    set(_hazard_elsewhere ${CMAKE_MATCH_3})
    set(_hazard_ticks ${CMAKE_MATCH_4})
    if(NOT _hazard_elsewhere EQUAL 0)
        file(STRINGS "${WORK_DIR}/state/openomf.log" _errors REGEX "Hazard check: hazard hit")
        list(JOIN _errors "\n" _errors)
        message(FATAL_ERROR "Hazard hits where no hazard is drawn:\n${_errors}")
    endif()
    if(_hazard_ticks EQUAL 0 OR _hazard_hits LESS HAZARD_CHECK)
        message(FATAL_ERROR "${REC}: ${_hazard_hits} hazard hits (at least ${HAZARD_CHECK} expected) and hazards "
                            "drawn in ${_hazard_ticks} ticks")
    endif()
    message(STATUS "Hazards drawn in ${_hazard_ticks} ticks; all ${_hazard_hits} hazard hits where a hazard is drawn")
endif()

if(HUD_CHECK)
    file(STRINGS "${WORK_DIR}/state/openomf.log" _summary REGEX "HUD check: [0-9]")
    if(NOT _summary MATCHES "HUD check: ([0-9]+) ticks with a HUD, ([0-9]+) HUDs checked, ([0-9]+) mismatches")
        message(FATAL_ERROR "No HUD check summary in ${WORK_DIR}/state/openomf.log")
    endif()
    set(_hud_ticks ${CMAKE_MATCH_1})
    set(_hud_checked ${CMAKE_MATCH_2})
    set(_hud_mismatches ${CMAKE_MATCH_3})
    if(NOT _hud_mismatches EQUAL 0)
        file(STRINGS "${WORK_DIR}/state/openomf.log" _errors REGEX "HUD check: tick")
        list(JOIN _errors "\n" _errors)
        message(FATAL_ERROR "The HD HUD showed something else than the game state:\n${_errors}")
    endif()
    if(_hud_ticks EQUAL 0)
        message(FATAL_ERROR "${REC}: no tick with a HUD was checked")
    endif()
    message(STATUS "HUD checked in ${_hud_ticks} ticks (${_hud_checked} HUDs): all match the game state")
endif()

if("$ENV{OMF_UPDATE_GOLDENS}" STREQUAL "1" AND NOT DEFINED MOD_PACK AND NOT DEFINED ROLLBACK AND NOT DEFINED HAZARD_CHECK)
    get_filename_component(_presentation_dir "${PRESENTATION_GOLDEN}" DIRECTORY)
    file(MAKE_DIRECTORY "${_presentation_dir}")
    file(WRITE "${PRESENTATION_GOLDEN}" "${_actual_events}")
    get_filename_component(_golden_dir "${GOLDEN}" DIRECTORY)
    file(MAKE_DIRECTORY "${_golden_dir}")
    # Store the REC by file name only so goldens do not depend on where the checkout lives.
    file(READ "${_trace}" _contents)
    string(REGEX REPLACE "(# rec [0-9]+ )[^\n]*[/\\\\]([^/\\\\\n]+)\n" "\\1\\2\n" _contents "${_contents}")
    file(WRITE "${GOLDEN}" "${_contents}")
    message(STATUS "Updated golden trace ${GOLDEN}")
    return()
endif()

if(NOT EXISTS "${GOLDEN}")
    message(STATUS "No golden trace for ${REC}; assertions passed")
    return()
endif()

file(READ "${_trace}" _actual)
string(REGEX REPLACE "(# rec [0-9]+ )[^\n]*[/\\\\]([^/\\\\\n]+)\n" "\\1\\2\n" _actual "${_actual}")
file(READ "${GOLDEN}" _expected)
string(REPLACE "\r\n" "\n" _expected "${_expected}")
if(NOT _actual STREQUAL _expected)
    include("${CMAKE_CURRENT_LIST_DIR}/TraceDiff.cmake")
    first_trace_difference("${_expected}" "${_actual}" _first)
    message(FATAL_ERROR "Simulation state trace differs from golden ${GOLDEN}\nFirst difference at ${_first}\n"
                        "Actual trace kept at ${_trace}")
endif()

if(NOT EXISTS "${PRESENTATION_GOLDEN}")
    message(FATAL_ERROR "State trace matches, but there are no golden presentation events: ${PRESENTATION_GOLDEN}")
endif()
file(READ "${PRESENTATION_GOLDEN}" _expected_events)
string(REPLACE "\r\n" "\n" _expected_events "${_expected_events}")
if(NOT _actual_events STREQUAL _expected_events)
    include("${CMAKE_CURRENT_LIST_DIR}/TraceDiff.cmake")
    first_trace_difference("${_expected_events}" "${_actual_events}" _first)
    message(FATAL_ERROR "Presentation events differ from golden ${PRESENTATION_GOLDEN}\nFirst difference at ${_first}\n"
                        "Actual events kept at ${_events}")
endif()
if(DEFINED ROLLBACK)
    # Effects: the event lines of the presentation golden, each once, and no effect cancelled
    string(REGEX REPLACE "[^\n]* (hud|shake) [^\n]*\n" "" _expected_effects "${_expected_events}")
    string(REGEX REPLACE "#[^\n]*\n" "" _expected_effects "${_expected_effects}")
    file(READ "${WORK_DIR}/effects.trace" _actual_effects)
    if(NOT _actual_effects STREQUAL _expected_effects)
        include("${CMAKE_CURRENT_LIST_DIR}/TraceDiff.cmake")
        first_trace_difference("${_expected_effects}" "${_actual_effects}" _first)
        message(FATAL_ERROR "Effects were missing, doubled or cancelled after going back in time\n"
                            "First difference at ${_first}\nActual effects kept at ${WORK_DIR}/effects.trace")
    endif()
    message(STATUS "${_rollbacks} rollbacks: every state run again was the same, each effect shown once")
endif()
message(STATUS "Assertions passed; state trace and presentation events match the goldens")
