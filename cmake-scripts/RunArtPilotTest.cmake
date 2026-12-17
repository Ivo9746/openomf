# The art pipeline for one HAR, end to end, with a pretend delivery (docs/hd-remaster/22-phase11-results.md).
# Invoked by CTest through RecTests.cmake:
#   cmake -DHDTOOL=<exe> -DRESOURCE_DIR=<dir> -DATLAS=<compiled pack of every file> -DWORK_DIR=<dir>
#         -P RunArtPilotTest.cmake
# 1. kit: the artist's kit for FIGHTR0 lists its 258 images.
# 2. A delivery of the first 40 images is IN PROGRESS; one of all images PASSES.
# 3. Each kind of broken delivery FAILS with its own message.
# 4. pack --partial --update puts the 40 images into a copy of ATLAS and keeps every other file's art.
# Leaves WORK_DIR/atlas (that copy, with the "shift" delivery) and WORK_DIR/shift for the viewer test.

foreach(_var HDTOOL RESOURCE_DIR ATLAS WORK_DIR)
    if(NOT DEFINED ${_var})
        message(FATAL_ERROR "RunArtPilotTest.cmake: ${_var} is not set")
    endif()
endforeach()
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${WORK_DIR}")

# run(<expected exit code: 0, nonzero or any> <regex the output must match> args...)
function(run _expect _regex)
    execute_process(COMMAND "${HDTOOL}" ${ARGN} RESULT_VARIABLE _result OUTPUT_VARIABLE _out ERROR_VARIABLE _out)
    if((_expect STREQUAL "0" AND NOT _result EQUAL 0) OR (_expect STREQUAL "nonzero" AND _result EQUAL 0))
        message(FATAL_ERROR "hdtool ${ARGN}: exit code ${_result}, expected ${_expect}\n${_out}")
    endif()
    if(NOT _out MATCHES "${_regex}")
        message(FATAL_ERROR "hdtool ${ARGN}: the output does not match '${_regex}'\n${_out}")
    endif()
endfunction()

run(0 "258 images to draw \\(306 frames, 229 with a colormask\\)" kit "${RESOURCE_DIR}" FIGHTR0 "${WORK_DIR}/kit" 2)
foreach(_file images.tsv README.txt reference/af/FIGHTR0/move1/sprite0.png guide/af/FIGHTR0/move1/sprite0.png
              mask-template/af/FIGHTR0/move1/sprite0.mask.png sheets/move1.png)
    if(NOT EXISTS "${WORK_DIR}/kit/${_file}")
        message(FATAL_ERROR "The kit has no ${_file}")
    endif()
endforeach()

run(0 "mock delivery of 40 images" mock "${RESOURCE_DIR}" FIGHTR0 "${WORK_DIR}/part" 2 --images 40)
run(nonzero "Asset FIGHTR0: IN PROGRESS \\(40 of 306 frames covered\\)"
    validate "${RESOURCE_DIR}" "${WORK_DIR}/part" --asset FIGHTR0)
run(0 "mock delivery of 258 images" mock "${RESOURCE_DIR}" FIGHTR0 "${WORK_DIR}/full" 2)
run(0 "Asset FIGHTR0: PASS[^,]" validate "${RESOURCE_DIR}" "${WORK_DIR}/full" --asset FIGHTR0)

set(_defects
    "shift|error: af/FIGHTR0/move1/sprite0.png is drawn \\+1.0, \\+0.0 original pixels off its anchor"
    "size|error: af/FIGHTR0/move1/sprite0.png is 90x166, expected 88x166"
    "mask|error: af/FIGHTR0/move1/sprite0.mask.png is missing"
    "normal|error: af/FIGHTR0/move1/sprite0.normal.png: [0-9]+ of [0-9]+ texels are not normals"
    "orphan|orphan: af/FIGHTR0/move1/sprite999.png")
foreach(_entry ${_defects})
    string(FIND "${_entry}" "|" _bar)
    string(SUBSTRING "${_entry}" 0 ${_bar} _defect)
    math(EXPR _bar "${_bar} + 1")
    string(SUBSTRING "${_entry}" ${_bar} -1 _message)
    run(0 "defect ${_defect}" mock "${RESOURCE_DIR}" FIGHTR0 "${WORK_DIR}/${_defect}" 2 --images 40 --defect ${_defect})
    run(nonzero "${_message}.*Asset FIGHTR0: FAIL" validate "${RESOURCE_DIR}" "${WORK_DIR}/${_defect}" --asset FIGHTR0)
endforeach()

# A partial delivery into a copy of the compiled pack
file(COPY "${ATLAS}/" DESTINATION "${WORK_DIR}/atlas")
file(STRINGS "${WORK_DIR}/atlas/atlas.tsv" _before)
list(FILTER _before EXCLUDE REGEX "^af/FIGHTR0/")
run(0 "FIGHTR0: 40 images" pack "${RESOURCE_DIR}" "${WORK_DIR}/shift" "${WORK_DIR}/atlas" --partial --update FIGHTR0)
file(STRINGS "${WORK_DIR}/atlas/atlas.tsv" _after)
set(_jaguar ${_after})
list(FILTER _jaguar INCLUDE REGEX "^af/FIGHTR0/")
list(FILTER _after EXCLUDE REGEX "^af/FIGHTR0/")
list(LENGTH _jaguar _jaguar_count)
if(NOT _jaguar_count EQUAL 40)
    message(FATAL_ERROR "The updated pack has ${_jaguar_count} FIGHTR0 frames, expected 40")
endif()
if(NOT _after STREQUAL _before)
    message(FATAL_ERROR "pack --update changed the art of other files than FIGHTR0")
endif()
message(STATUS "Art pilot: kit, 2 deliveries, 5 defects caught, partial update of the pack")
