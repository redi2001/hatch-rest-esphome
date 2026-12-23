# Work on build-local copies. Fail if a patch drifts or the Sendspin version is untested.
include_guard(GLOBAL)

function(hatch_patch component root relative patch)
  idf_component_get_property(lib ${component} COMPONENT_LIB)
  get_target_property(sources ${lib} SOURCES)
  get_filename_component(filename "${relative}" NAME)
  get_filename_component(original_dir "${root}/${relative}" DIRECTORY)
  list(LENGTH sources before)
  list(FILTER sources EXCLUDE REGEX "(^|/)${filename}$")
  list(LENGTH sources after)
  math(EXPR removed "${before} - ${after}")
  if(NOT removed EQUAL 1)
    message(FATAL_ERROR "Expected one ${filename} in ${component}, got ${removed}")
  endif()

  set(work "${CMAKE_BINARY_DIR}/hatch_stream/${component}")
  set(diff "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${patch}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${diff}" "${root}/${relative}")
  # Apply in a staging folder. Only rebuild the object when the result changed.
  configure_file("${root}/${relative}" "${work}/stage/${relative}" COPYONLY)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${work}"
            git apply --no-index --whitespace=nowarn "${diff}"
    WORKING_DIRECTORY "${work}/stage"
    RESULT_VARIABLE status)
  if(NOT status EQUAL 0)
    message(FATAL_ERROR "Cannot apply ${patch}. Check the pinned ESPHome and Sendspin versions.")
  endif()
  set(output "${work}/${filename}")
  configure_file("${work}/stage/${relative}" "${output}" COPYONLY)
  set_property(SOURCE "${output}" TARGET_DIRECTORY ${lib} APPEND PROPERTY INCLUDE_DIRECTORIES "${original_dir}")
  list(APPEND sources "${output}")
  set_property(TARGET ${lib} PROPERTY SOURCES ${sources})
endfunction()

function(hatch_stream_sources)
  hatch_patch(src "${CMAKE_SOURCE_DIR}/src" esphome/components/wifi/wifi_component.cpp boot-scan.patch)
  idf_component_get_property(sendspin sendspin__sendspin-cpp COMPONENT_DIR)
  set(manifest "${sendspin}/idf_component.yml")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${manifest}")
  file(STRINGS "${manifest}" version REGEX "^version: ")
  if(version STREQUAL "version: 0.9.3")
    set(patch recovery.patch)
  elseif(version STREQUAL "version: 0.10.0")
    # Sendspin now handles starvation and partially late chunks itself.
    # Only the initial fill for the Hatch speaker still needs adjusting.
    set(patch prime-0.10.patch)
  else()
    message(FATAL_ERROR "Review Hatch audio patches for sendspin-cpp (${version})")
  endif()
  hatch_patch(sendspin__sendspin-cpp "${sendspin}" src/sync_task.cpp "${patch}")
endfunction()

# The IDF component libraries are available after project() returns.
cmake_language(DEFER CALL hatch_stream_sources)
