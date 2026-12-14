# Scene tour test for the renderers. Invoked by CTest through RecTests.cmake:
#   cmake -DOPENOMF=<exe> -DIMGDIFF=<exe> -DRESOURCE_DIR=<dir> -DWORK_DIR=<dir> -DHD_PACK=<dir> -DHD_GOLDEN_DIR=<dir>
#         [-DMESA_DIR=<dir>] -P RunSceneTour.cmake
# Shows every scene (--scene-tour) on Mesa llvmpipe three times and captures each one:
#   1. OpenGL3 (Original)
#   2. OpenGL3-HD without a pack (Original+): every capture must equal run 1 pixel for pixel
#   3. OpenGL3-HD with HD_PACK (HD): every scene must render with HD art; captures are compared with HD_GOLDEN_DIR
# Set OMF_UPDATE_GOLDENS=1 to (re)write the HD golden images instead of comparing.

foreach(_var OPENOMF IMGDIFF RESOURCE_DIR WORK_DIR HD_PACK HD_GOLDEN_DIR)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "RunSceneTour.cmake: ${_var} is not set")
    endif()
endforeach()

set(_tour_ticks 100)
set(_tour_shots 17)

file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

set(_exe "${OPENOMF}")
if(MESA_DIR)
    get_filename_component(_exe_name "${OPENOMF}" NAME)
    file(COPY "${OPENOMF}" "${MESA_DIR}/opengl32.dll" "${MESA_DIR}/libgallium_wgl.dll" DESTINATION "${WORK_DIR}")
    set(_exe "${WORK_DIR}/${_exe_name}")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/NoControllers.cmake")
set(ENV{OPENOMF_RESOURCE_PATH} "${RESOURCE_DIR}")
set(ENV{GALLIUM_DRIVER} "llvmpipe")
set(ENV{LIBGL_ALWAYS_SOFTWARE} "1")

# Runs the tour; sets <name>_log to the game's log text.
function(run_tour name)
    set(_dir "${WORK_DIR}/${name}")
    file(MAKE_DIRECTORY "${_dir}/state" "${_dir}/config" "${_dir}/shots")
    set(ENV{OPENOMF_STATE_PATH} "${_dir}/state")
    set(ENV{OPENOMF_CONFIG_PATH} "${_dir}/config")
    execute_process(
        COMMAND "${_exe}" --force-audio-backend=NULL --log-level=INFO --warp --seed=1 --scene-tour=${_tour_ticks}
                --screenshot-dir "${_dir}/shots" ${ARGN}
        WORKING_DIRECTORY "${WORK_DIR}"
        RESULT_VARIABLE _result
        OUTPUT_VARIABLE _output
        ERROR_VARIABLE _output)
    file(GLOB_RECURSE _logs "${_dir}/state/*.log")
    set(_log "")
    foreach(_file ${_logs})
        file(READ "${_file}" _text)
        string(APPEND _log "${_text}")
    endforeach()
    if(NOT _result EQUAL 0)
        message(FATAL_ERROR "Scene tour '${name}' failed (exit code ${_result})\n${_output}\n${_log}")
    endif()
    if(NOT _log MATCHES "\\* Renderer: [^\n]*llvmpipe")
        message(FATAL_ERROR "The scene tour needs Mesa llvmpipe.\n"
                            "On Windows set OMF_TEST_MESA_DIR to a folder with Mesa's opengl32.dll and libgallium_wgl.dll.")
    endif()
    file(GLOB _shots RELATIVE "${_dir}/shots" "${_dir}/shots/*.png")
    list(LENGTH _shots _count)
    if(NOT _count EQUAL _tour_shots)
        message(FATAL_ERROR "Scene tour '${name}' captured ${_count} scenes instead of ${_tour_shots}: ${_shots}")
    endif()
    set(${name}_log "${_log}" PARENT_SCOPE)
endfunction()

run_tour(original --force-renderer=OpenGL3)
run_tour(original_plus --force-renderer=OpenGL3-HD "--hd-pack=${WORK_DIR}/no-pack")
run_tour(hd --force-renderer=OpenGL3-HD "--hd-pack=${HD_PACK}")

set(_failures "")
file(GLOB _shots RELATIVE "${WORK_DIR}/original/shots" "${WORK_DIR}/original/shots/*.png")
foreach(_name ${_shots})
    execute_process(
        COMMAND "${IMGDIFF}" "${WORK_DIR}/original/shots/${_name}" "${WORK_DIR}/original_plus/shots/${_name}"
                "${WORK_DIR}/original_plus/shots/diff-${_name}"
        RESULT_VARIABLE _diff_result
        OUTPUT_VARIABLE _diff_output
        ERROR_VARIABLE _diff_output)
    if(NOT _diff_result EQUAL 0)
        string(APPEND _failures "  Original+ ${_name}: ${_diff_output}")
    endif()
endforeach()

# HD mode: art must actually come from the pack, and stay as it was
string(REGEX MATCHALL "HD pack: loaded [A-Z0-9_]+" _loaded "${hd_log}")
list(LENGTH _loaded _loaded_count)
if(_loaded_count LESS 10)
    string(APPEND _failures "  HD: only ${_loaded_count} texture arrays were loaded (${_loaded})\n")
endif()
foreach(_name ${_shots})
    set(_shot "${WORK_DIR}/hd/shots/${_name}")
    if("$ENV{OMF_UPDATE_GOLDENS}" STREQUAL "1")
        file(MAKE_DIRECTORY "${HD_GOLDEN_DIR}")
        file(COPY "${_shot}" DESTINATION "${HD_GOLDEN_DIR}")
        continue()
    endif()
    if(NOT EXISTS "${HD_GOLDEN_DIR}/${_name}")
        string(APPEND _failures "  HD ${_name}: no golden image\n")
        continue()
    endif()
    execute_process(
        COMMAND "${IMGDIFF}" "${HD_GOLDEN_DIR}/${_name}" "${_shot}" "${WORK_DIR}/hd/shots/diff-${_name}"
        RESULT_VARIABLE _diff_result
        OUTPUT_VARIABLE _diff_output
        ERROR_VARIABLE _diff_output)
    if(NOT _diff_result EQUAL 0)
        string(APPEND _failures "  HD ${_name}: ${_diff_output}")
    endif()
endforeach()

if(NOT _failures STREQUAL "")
    message(FATAL_ERROR "Scene tour differences:\n${_failures}Captures are in ${WORK_DIR}")
endif()
message(STATUS "Scene tour: ${_tour_shots} scenes, Original+ equals Original, HD loaded ${_loaded_count} arrays")
