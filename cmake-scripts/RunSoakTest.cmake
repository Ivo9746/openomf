# AI-vs-AI determinism soak test. Invoked by CTest through RecTests.cmake:
#   cmake -DOPENOMF=<exe> -DRESOURCE_DIR=<dir> -DMATCHES=<n> -DSEED=<n> -DGOLDEN=<file.trace>
#         -DWORK_DIR=<dir> [-DHAR=<id>] [-DSAMPLED=ON] -P RunSoakTest.cmake
# Plays <n> seeded demo matches twice; both runs must produce identical simulation traces, which
# must also match the golden. Set OMF_UPDATE_GOLDENS=1 to (re)write the golden instead.
#   HAR:     player 1 always uses this HAR and player 2 cycles through all of them (--demo-soak-har).
#   SAMPLED: the golden keeps only every 50th tick and the last tick of each match, plus an MD5 of all ticks of
#            the match. Every tick still counts, but a mismatch is reported to the nearest 50 ticks.

foreach(_var OPENOMF RESOURCE_DIR MATCHES SEED GOLDEN WORK_DIR)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "RunSoakTest.cmake: ${_var} is not set")
    endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/TraceDiff.cmake")

# Keeps headers, every 50th tick, the last tick of each match and an MD5 over all of its ticks.
function(sample_trace trace out)
    string(REGEX REPLACE "\n$" "" _lines "${trace}")
    string(REPLACE "\n" ";" _lines "${_lines}")
    set(_result "")
    set(_pending "")
    set(_match "")
    foreach(_line IN LISTS _lines ITEMS "#")
        if(_line MATCHES "^#")
            if(_match)
                string(MD5 _md5 "${_match}")
                string(APPEND _result "${_pending}# md5 ${_md5}\n")
            endif()
            if(NOT _line STREQUAL "#")
                string(APPEND _result "${_line}\n")
            endif()
            set(_pending "")
            set(_match "")
            continue()
        endif()
        string(APPEND _match "${_line}\n")
        if(_line MATCHES "^[0-9]*[05]0 ")
            string(APPEND _result "${_line}\n")
            set(_pending "")
        else()
            set(_pending "${_line}\n")
        endif()
    endforeach()
    set(${out} "${_result}" PARENT_SCOPE)
endfunction()

set(_har_args "")
if(DEFINED HAR)
    set(_har_args "--demo-soak-har=${HAR}")
endif()

file(REMOVE_RECURSE "${WORK_DIR}")
include("${CMAKE_CURRENT_LIST_DIR}/NoControllers.cmake")
set(ENV{OPENOMF_RESOURCE_PATH} "${RESOURCE_DIR}")

foreach(_run a b)
    file(MAKE_DIRECTORY "${WORK_DIR}/${_run}/state" "${WORK_DIR}/${_run}/config")
    set(ENV{OPENOMF_STATE_PATH} "${WORK_DIR}/${_run}/state")
    set(ENV{OPENOMF_CONFIG_PATH} "${WORK_DIR}/${_run}/config")
    execute_process(
        COMMAND "${OPENOMF}" --force-audio-backend=NULL --force-renderer=NULL --log-level=WARN --warp
                "--seed=${SEED}" "--demo-soak=${MATCHES}" ${_har_args}
                --state-trace "${WORK_DIR}/${_run}/soak.trace"
        WORKING_DIRECTORY "${WORK_DIR}/${_run}"
        RESULT_VARIABLE _result
        OUTPUT_VARIABLE _output
        ERROR_VARIABLE _output)
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Soak run ${_run} failed (exit code ${_result})\n${_output}")
    endif()
    file(READ "${WORK_DIR}/${_run}/soak.trace" "_trace_${_run}")
endforeach()

string(REGEX MATCHALL "# arena [^\n]*" _matches "${_trace_a}")
list(LENGTH _matches _match_count)
if(NOT _match_count EQUAL MATCHES)
    message(FATAL_ERROR "Expected ${MATCHES} matches in the trace, found ${_match_count}")
endif()
if(DEFINED HAR)
    set(_opponent 0)
    foreach(_match IN LISTS _matches)
        math(EXPR _expected_har "${_opponent} % 11")
        if(NOT _match MATCHES " har ${HAR} ${_expected_har} ")
            message(FATAL_ERROR "Match ${_opponent} should be HAR ${HAR} against ${_expected_har}, got '${_match}'")
        endif()
        math(EXPR _opponent "${_opponent} + 1")
    endforeach()
endif()

if(NOT _trace_a STREQUAL _trace_b)
    first_trace_difference("${_trace_a}" "${_trace_b}" _first)
    message(FATAL_ERROR "Two runs with the same seed produced different simulation traces.\n"
                        "First difference (run a = expected, run b = actual) at ${_first}\n"
                        "  ${WORK_DIR}/a/soak.trace\n  ${WORK_DIR}/b/soak.trace")
endif()

if(SAMPLED)
    sample_trace("${_trace_a}" _trace_a)
endif()
if("$ENV{OMF_UPDATE_GOLDENS}" STREQUAL "1")
    file(WRITE "${GOLDEN}" "${_trace_a}")
    message(STATUS "Updated golden trace ${GOLDEN}")
    return()
endif()
if(NOT EXISTS "${GOLDEN}")
    message(FATAL_ERROR "No golden trace ${GOLDEN}. Create it with OMF_UPDATE_GOLDENS=1.")
endif()
file(READ "${GOLDEN}" _expected)
string(REPLACE "\r\n" "\n" _expected "${_expected}")
if(NOT _trace_a STREQUAL _expected)
    first_trace_difference("${_expected}" "${_trace_a}" _first)
    message(FATAL_ERROR "Soak trace differs from golden ${GOLDEN}\nFirst difference at ${_first}\n"
                        "Actual trace: ${WORK_DIR}/a/soak.trace")
endif()
message(STATUS "${_match_count} matches, identical across runs:\n${_matches}")
