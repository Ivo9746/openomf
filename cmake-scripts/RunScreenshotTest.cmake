# Golden screenshot test for the classic renderer. Invoked by CTest through RecTests.cmake:
#   cmake -DOPENOMF=<exe> -DIMGDIFF=<exe> -DRESOURCE_DIR=<dir> -DREC=<file.REC> -DTICKS=<t1;t2;...>
#         -DGOLDEN_DIR=<dir> -DTRACE_GOLDEN=<file.trace> -DWORK_DIR=<dir> [-DMESA_DIR=<dir>]
#         [-DRENDERER=<name>] [-DGAME_ARGS=<arg;arg>] [-DDIFFERENT_FROM=<dir>] -P RunScreenshotTest.cmake
# Plays the REC through the OpenGL3 renderer on Mesa llvmpipe (software rendering, so results do not depend on
# the GPU or its driver), captures the screen right after each tick in TICKS and compares the pixels with
# GOLDEN_DIR/rec0-tick<NNNNN>.png. The simulation trace must still match the REC's golden trace.
# RENDERER (default OpenGL3) and GAME_ARGS run another renderer against the same or other golden images.
# DIFFERENT_FROM: at least one capture must differ from the image of the same name there (a test of an option
# that changes the picture, such as interpolation, must not pass by drawing the plain frames).
# The HD effects (particles, screen shake v2, lighting, soft shadows, bloom, parallax, arena ambience) are off and the
# HUD is classic unless GAME_ARGS sets them:
# golden images show the classic presentation, and a test of the effects asks for them.
# Set OMF_UPDATE_GOLDENS=1 to (re)write the golden images instead of comparing.

foreach(_var OPENOMF IMGDIFF RESOURCE_DIR REC TICKS GOLDEN_DIR TRACE_GOLDEN WORK_DIR)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "RunScreenshotTest.cmake: ${_var} is not set")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}/state" "${WORK_DIR}/config" "${WORK_DIR}/shots")

# On Windows, Mesa's opengl32.dll is picked up from the executable's folder: run a private copy.
set(_exe "${OPENOMF}")
if(MESA_DIR)
    get_filename_component(_exe_name "${OPENOMF}" NAME)
    file(COPY "${OPENOMF}" "${MESA_DIR}/opengl32.dll" "${MESA_DIR}/libgallium_wgl.dll" DESTINATION "${WORK_DIR}")
    set(_exe "${WORK_DIR}/${_exe_name}")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/NoControllers.cmake")
set(ENV{OPENOMF_RESOURCE_PATH} "${RESOURCE_DIR}")
set(ENV{OPENOMF_STATE_PATH} "${WORK_DIR}/state")
set(ENV{OPENOMF_CONFIG_PATH} "${WORK_DIR}/config")
set(ENV{GALLIUM_DRIVER} "llvmpipe")
set(ENV{LIBGL_ALWAYS_SOFTWARE} "1")

if(NOT DEFINED RENDERER OR RENDERER STREQUAL "")
    set(RENDERER "OpenGL3")
endif()
set(_shot_args ${GAME_ARGS})
if(NOT "${GAME_ARGS}" MATCHES "--particles")
    list(APPEND _shot_args "--particles=off")
endif()
if(NOT "${GAME_ARGS}" MATCHES "--shake")
    list(APPEND _shot_args "--shake=classic")
endif()
if(NOT "${GAME_ARGS}" MATCHES "--lighting")
    list(APPEND _shot_args "--lighting=off")
endif()
if(NOT "${GAME_ARGS}" MATCHES "--shadows")
    list(APPEND _shot_args "--shadows=classic")
endif()
if(NOT "${GAME_ARGS}" MATCHES "--bloom")
    list(APPEND _shot_args "--bloom=off")
endif()
if(NOT "${GAME_ARGS}" MATCHES "--parallax")
    list(APPEND _shot_args "--parallax=off")
endif()
if(NOT "${GAME_ARGS}" MATCHES "--ambient")
    list(APPEND _shot_args "--ambient=off")
endif()
if(NOT "${GAME_ARGS}" MATCHES "--hud")
    list(APPEND _shot_args "--hud=classic")
endif()
foreach(_tick ${TICKS})
    list(APPEND _shot_args "--screenshot-at=${_tick}")
endforeach()

execute_process(
    COMMAND "${_exe}" --force-audio-backend=NULL --force-renderer=${RENDERER} --log-level=INFO --warp --seed=1
            --screenshot-dir "${WORK_DIR}/shots" ${_shot_args} --state-trace "${WORK_DIR}/state.trace"
            --play "${REC}"
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE _result
    OUTPUT_VARIABLE _output
    ERROR_VARIABLE _output)
if(NOT _result EQUAL 0)
    message(FATAL_ERROR "Game run failed (exit code ${_result}): ${REC}\n${_output}")
endif()

# Refuse to compare images from anything but llvmpipe.
file(GLOB_RECURSE _logs "${WORK_DIR}/state/*.log")
set(_gl_renderer "")
foreach(_log ${_logs})
    file(STRINGS "${_log}" _lines REGEX "\\* Renderer: ")
    if(_lines)
        list(GET _lines 0 _gl_renderer)
    endif()
endforeach()
if(NOT _gl_renderer MATCHES "llvmpipe")
    message(FATAL_ERROR "Screenshot tests need Mesa llvmpipe, but the GL renderer was: '${_gl_renderer}'.\n"
                        "On Windows set OMF_TEST_MESA_DIR to a folder with Mesa's opengl32.dll and libgallium_wgl.dll.")
endif()

# Rendering must not change the simulation.
if(EXISTS "${TRACE_GOLDEN}")
    file(READ "${WORK_DIR}/state.trace" _actual)
    string(REGEX REPLACE "(# rec [0-9]+ )[^\n]*[/\\\\]([^/\\\\\n]+)\n" "\\1\\2\n" _actual "${_actual}")
    file(READ "${TRACE_GOLDEN}" _expected)
    string(REPLACE "\r\n" "\n" _expected "${_expected}")
    if(NOT _actual STREQUAL _expected)
        include("${CMAKE_CURRENT_LIST_DIR}/TraceDiff.cmake")
        first_trace_difference("${_expected}" "${_actual}" _first)
        message(FATAL_ERROR "Simulation trace with the ${RENDERER} renderer differs from ${TRACE_GOLDEN}\n"
                            "First difference at ${_first}")
    endif()
endif()

set(_failures "")
foreach(_tick ${TICKS})
    string(LENGTH "${_tick}" _len)
    math(EXPR _pad "5 - ${_len}")
    string(REPEAT "0" ${_pad} _zeros)
    set(_name "rec0-tick${_zeros}${_tick}.png")
    set(_shot "${WORK_DIR}/shots/${_name}")
    if(NOT EXISTS "${_shot}")
        string(APPEND _failures "  ${_name}: no screenshot was taken (tick not reached?)\n")
        continue()
    endif()
    if("$ENV{OMF_UPDATE_GOLDENS}" STREQUAL "1")
        file(MAKE_DIRECTORY "${GOLDEN_DIR}")
        file(COPY "${_shot}" DESTINATION "${GOLDEN_DIR}")
        continue()
    endif()
    if(NOT EXISTS "${GOLDEN_DIR}/${_name}")
        string(APPEND _failures "  ${_name}: no golden image\n")
        continue()
    endif()
    # imgdiff reads a copy: long checkout paths can pass the Windows path limit, which CMake handles but imgdiff not.
    file(COPY "${GOLDEN_DIR}/${_name}" DESTINATION "${WORK_DIR}/golden")
    execute_process(
        COMMAND "${IMGDIFF}" "${WORK_DIR}/golden/${_name}" "${_shot}" "${WORK_DIR}/shots/diff-${_name}"
        RESULT_VARIABLE _diff_result
        OUTPUT_VARIABLE _diff_output
        ERROR_VARIABLE _diff_output)
    if(NOT _diff_result EQUAL 0)
        string(APPEND _failures "  ${_name}: ${_diff_output}")
    endif()
endforeach()

if(DEFINED DIFFERENT_FROM AND NOT DIFFERENT_FROM STREQUAL "" AND _failures STREQUAL "")
    set(_differ 0)
    foreach(_tick ${TICKS})
        string(LENGTH "${_tick}" _len)
        math(EXPR _pad "5 - ${_len}")
        string(REPEAT "0" ${_pad} _zeros)
        set(_name "rec0-tick${_zeros}${_tick}.png")
        file(COPY "${DIFFERENT_FROM}/${_name}" DESTINATION "${WORK_DIR}/other")
        execute_process(
            COMMAND "${IMGDIFF}" "${WORK_DIR}/other/${_name}" "${WORK_DIR}/shots/${_name}"
            RESULT_VARIABLE _other_result
            OUTPUT_QUIET ERROR_QUIET)
        if(NOT _other_result EQUAL 0)
            math(EXPR _differ "${_differ} + 1")
        endif()
    endforeach()
    if(_differ EQUAL 0)
        string(APPEND _failures "  every capture equals the one in ${DIFFERENT_FROM}\n")
    else()
        message(STATUS "${_differ} capture(s) differ from ${DIFFERENT_FROM}, as they should")
    endif()
endif()

if(NOT _failures STREQUAL "")
    message(FATAL_ERROR "${RENDERER} output differs from the golden images (${_gl_renderer}):\n${_failures}"
                        "Captures are in ${WORK_DIR}/shots")
endif()
if("$ENV{OMF_UPDATE_GOLDENS}" STREQUAL "1")
    message(STATUS "Updated golden images in ${GOLDEN_DIR}")
else()
    message(STATUS "All screenshots match (${_gl_renderer})")
endif()
