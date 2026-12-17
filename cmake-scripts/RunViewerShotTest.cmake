# Golden screenshot test of the HD art viewer (src/game/art_viewer.h). Invoked by CTest through RecTests.cmake:
#   cmake -DOPENOMF=<exe> -DIMGDIFF=<exe> -DRESOURCE_DIR=<dir> -DHD_PACK=<compiled pack> -DART_DIR=<source pack>
#         -DSPEC=<viewer spec> -DGOLDEN=<file.png> -DWORK_DIR=<dir> [-DMESA_DIR=<dir>] -P RunViewerShotTest.cmake
# Opens the viewer with SPEC on Mesa llvmpipe at 960x600, lets it save one screenshot and compares that with GOLDEN.
# Set OMF_UPDATE_GOLDENS=1 to (re)write the golden image instead of comparing.

foreach(_var OPENOMF IMGDIFF RESOURCE_DIR HD_PACK ART_DIR SPEC GOLDEN WORK_DIR)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "RunViewerShotTest.cmake: ${_var} is not set")
    endif()
endforeach()

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}/state" "${WORK_DIR}/config")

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

set(_shot "${WORK_DIR}/viewer.png")
execute_process(
    COMMAND "${_exe}" --force-audio-backend=NULL --force-renderer=OpenGL3-HD --log-level=INFO --window=960x600
            "--hd-pack=${HD_PACK}" "--viewer=${SPEC}" "--viewer-art=${ART_DIR}" "--viewer-shot=${_shot}"
    WORKING_DIRECTORY "${WORK_DIR}"
    RESULT_VARIABLE _result
    OUTPUT_VARIABLE _output
    ERROR_VARIABLE _output)
if(NOT _result EQUAL 0 OR NOT EXISTS "${_shot}")
    message(FATAL_ERROR "The viewer saved no screenshot (exit code ${_result}): ${SPEC}\n${_output}")
endif()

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

if("$ENV{OMF_UPDATE_GOLDENS}" STREQUAL "1")
    get_filename_component(_golden_dir "${GOLDEN}" DIRECTORY)
    file(MAKE_DIRECTORY "${_golden_dir}")
    file(COPY_FILE "${_shot}" "${GOLDEN}")
    message(STATUS "Updated ${GOLDEN}")
    return()
endif()
if(NOT EXISTS "${GOLDEN}")
    message(FATAL_ERROR "No golden image ${GOLDEN}")
endif()
# imgdiff reads a copy: long checkout paths can pass the Windows path limit
file(COPY_FILE "${GOLDEN}" "${WORK_DIR}/golden.png")
execute_process(
    COMMAND "${IMGDIFF}" "${WORK_DIR}/golden.png" "${_shot}" "${WORK_DIR}/diff.png"
    RESULT_VARIABLE _diff_result
    OUTPUT_VARIABLE _diff_output
    ERROR_VARIABLE _diff_output)
if(NOT _diff_result EQUAL 0)
    message(FATAL_ERROR "The viewer's screenshot differs from ${GOLDEN} (${_gl_renderer}): ${_diff_output}"
                        "Screenshot in ${_shot}")
endif()
message(STATUS "The viewer's screenshot matches (${_gl_renderer})")
