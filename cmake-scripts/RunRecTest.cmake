# Runs one REC replay test. Invoked by CTest through RecTests.cmake:
#   cmake -DOPENOMF=<exe> -DRESOURCE_DIR=<dir> -DREC=<file.REC> -DDESCRIPTION=<text> -DGOLDEN=<file.trace>
#         -DWORK_DIR=<dir> -DEXPECT_FAIL=<ON|OFF> -P RunRecTest.cmake
# Set the environment variable OMF_UPDATE_GOLDENS=1 to (re)write the golden trace instead of comparing.

foreach(_var OPENOMF RESOURCE_DIR REC GOLDEN WORK_DIR)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "RunRecTest.cmake: ${_var} is not set")
    endif()
endforeach()

# Isolated state/config folders so tests never touch the user's own settings or saves.
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}/state" "${WORK_DIR}/config")
include("${CMAKE_CURRENT_LIST_DIR}/NoControllers.cmake")
set(ENV{OPENOMF_RESOURCE_PATH} "${RESOURCE_DIR}")
set(ENV{OPENOMF_STATE_PATH} "${WORK_DIR}/state")
set(ENV{OPENOMF_CONFIG_PATH} "${WORK_DIR}/config")

set(_trace "${WORK_DIR}/state.trace")
execute_process(
    COMMAND "${OPENOMF}" --force-audio-backend=NULL --force-renderer=NULL --log-level=WARN --warp --seed=1
            --state-trace "${_trace}" --play "${REC}" --play-description "${DESCRIPTION}"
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
    message(FATAL_ERROR "REC test failed (exit code ${_result}): ${REC}\n${DESCRIPTION}\n${_output}")
endif()

if(NOT EXISTS "${_trace}")
    message(FATAL_ERROR "No state trace was written for ${REC}")
endif()

if("$ENV{OMF_UPDATE_GOLDENS}" STREQUAL "1")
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
message(STATUS "Assertions passed and state trace matches golden")
