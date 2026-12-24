# The tree of blocks is the build (docs/adr/0094): one leaf of src/ is one library with its own tests, and what it
# links is read from its card. A leaf's CMakeLists.txt says only what the card does not know:
#
#   kk_block([LIBS <libraries of others>...] [PUBLIC_LIBS <the same, seen through the leaf's headers>...]
#            [TEST_LIBS <...>...] [SLOW "<test case>"...] [SERIAL "<test case>"...])
#
# tests/contract holds what a block promises through its api, tests/unit what it keeps inside: only these see the headers of src/.
#
# src/base/text/{block.ksl,include,src,tests} -> the library kk_base_text, the program kk_base_text_tests, the CTest
# names "base.text/<test case>" and the label "base.text" (`ctest -L base` runs a whole layer). SLOW test cases (real
# builds of reference projects, minutes each) also get the label "slow": `ctest --preset dev-fast` (or -LE slow) leaves
# them out, `ctest --preset dev -L slow` runs them. SERIAL: timing tests, they run alone.

# The block of the current folder: src/base/text -> base.text.
function(kk_block_id out)
  file(RELATIVE_PATH rel "${PROJECT_SOURCE_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}")
  string(REPLACE "/" "." rel "${rel}")
  set(${out} "${rel}" PARENT_SCOPE)
endfunction()

# The libraries of the blocks the card of the current folder names in its `use` and `call` lines. A new link in the
# card runs the configure step again; a block that is not there does not link.
function(kk_block_links out)
  set(card "${CMAKE_CURRENT_SOURCE_DIR}/block.ksl")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${card}")
  file(STRINGS "${card}" lines REGEX "^(use|call)[ \t]")
  set(links "")
  foreach(line IN LISTS lines)
    string(REGEX REPLACE "^(use|call)[ \t]+([A-Za-z0-9_.]+).*$" "\\2" id "${line}")
    string(REPLACE "." "_" id "${id}")
    list(APPEND links "kk_${id}")
  endforeach()
  list(REMOVE_DUPLICATES links)
  set(${out} "${links}" PARENT_SCOPE)
endfunction()

function(kk_block)
  cmake_parse_arguments(ARG "" "" "LIBS;PUBLIC_LIBS;TEST_LIBS;SLOW;SERIAL" ${ARGN})
  kk_block_id(id)
  kk_block_links(links)
  string(REPLACE "." "_" target "kk_${id}")
  file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
  add_library(${target} STATIC ${sources})
  target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include" PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_features(${target} PUBLIC cxx_std_23)
  target_link_libraries(${target} PUBLIC ${links} ${ARG_PUBLIC_LIBS} PRIVATE ${ARG_LIBS})
  kk_set_warnings(${target})
  set_property(GLOBAL APPEND PROPERTY KK_BLOCKS ${target})
  file(GLOB tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/contract/*.cpp")
  file(GLOB unit_tests CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/*.cpp")
  if(unit_tests)
    set_source_files_properties(${unit_tests} PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/src")
    list(APPEND tests ${unit_tests})
  endif()
  if(KARKAS_TESTS AND tests)
    kk_tests(${id} SOURCES ${tests} LIBS ${target} ${ARG_LIBS} ${ARG_TEST_LIBS} SLOW ${ARG_SLOW} SERIAL ${ARG_SERIAL})
  endif()
endfunction()

# The program of an entry block: kk_program(karkas [LIBS ...]) links what the card names, as kk_block does.
function(kk_program name)
  cmake_parse_arguments(ARG "" "" "LIBS" ${ARGN})
  kk_block_links(links)
  file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
  add_executable(${name} ${sources})
  target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
  target_compile_features(${name} PRIVATE cxx_std_23)
  target_link_libraries(${name} PRIVATE ${links} ${ARG_LIBS})
  kk_set_warnings(${name})
endfunction()

# On Windows a test program gets the manifest of Karkas's own programs (UTF-8 as the code page of narrow
# functions, long paths): the tests see names as karkas sees them, and CTest can name a test case with a letter
# outside the system's code page (ADR 0074).
function(kk_test_manifest target)
  if(WIN32)
    set(rc "${PROJECT_BINARY_DIR}/rc/tests.rc")
    if(NOT EXISTS "${rc}")
      file(WRITE "${rc}" "1 24 \"${PROJECT_SOURCE_DIR}/packaging/windows/karkas.manifest\"\n")
    endif()
    target_sources(${target} PRIVATE "${rc}")
  endif()
endfunction()

# The test program of a block: kk_base_text_tests for base.text.
function(kk_tests id)
  cmake_parse_arguments(ARG "" "" "SOURCES;LIBS;SLOW;SERIAL" ${ARGN})
  string(REPLACE "." "_" target "kk_${id}")
  set(tests ${target}_tests)
  add_executable(${tests} ${ARG_SOURCES})
  target_link_libraries(${tests} PRIVATE ${ARG_LIBS} kk_test_support)
  kk_set_warnings(${tests})
  kk_test_manifest(${tests})
  # A test that ran no case failed to run (a ';' in a TEST_CASE name cuts the name CTest passes
  # back, and such tests "passed" with 0 cases): FAIL_REGULAR_EXPRESSION makes it visible. No '|' in it: the
  # command that finds the tests goes through cmd.exe on Windows, which takes it for a pipe (ADR 0074).
  doctest_discover_tests(${tests}
    TEST_PREFIX "${id}/"
    PROPERTIES LABELS ${id} FAIL_REGULAR_EXPRESSION "test cases: *0 "
    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
  # SERIAL: timing tests (a perf budget in ms) run alone; next to parallel builds they measure the load.
  if(ARG_SERIAL)
    set(serial_content "")
    foreach(test_case IN LISTS ARG_SERIAL)
      string(APPEND serial_content "set_tests_properties([==[${id}/${test_case}]==] PROPERTIES RUN_SERIAL TRUE)\n")
    endforeach()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${target}_serial.cmake" "${serial_content}")
    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${CMAKE_CURRENT_BINARY_DIR}/${target}_serial.cmake")
  endif()
  # The discovered tests come from an include file CTest reads at run time; a second include file,
  # read after it, adds the label "slow" to the named cases (ADR 0029). Their reference builds get
  # ccache when it is there (CMake takes CMAKE_<LANG>_COMPILER_LAUNCHER from the environment; the
  # base dir and no cwd hash let the unique temp folders of the tests share the cache).
  if(ARG_SLOW)
    set(slow_file "${CMAKE_CURRENT_BINARY_DIR}/${target}_slow_labels.cmake")
    set(env "")
    if(KK_CCACHE)
      set(env " ENVIRONMENT \"CMAKE_CXX_COMPILER_LAUNCHER=${KK_CCACHE};CMAKE_C_COMPILER_LAUNCHER=${KK_CCACHE};CCACHE_BASEDIR=${CMAKE_BINARY_DIR}/test_tmp;CCACHE_NOHASHDIR=1\"")
    endif()
    set(content "")
    foreach(test_case IN LISTS ARG_SLOW)
      string(APPEND content "set_tests_properties([==[${id}/${test_case}]==] PROPERTIES LABELS \"${id};slow\"${env})\n")
    endforeach()
    file(WRITE "${slow_file}" "${content}")
    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${slow_file}")
  endif()
endfunction()

# <out>: the hash of these files; a change of one runs the configure step again. What a program keeps from a run of the
# code in them (the index: the facts and issues of the analysis) is made anew when it differs.
function(kk_files_hash out)
  set(_all "")
  foreach(_f IN LISTS ARGN)
    get_filename_component(_path "${_f}" ABSOLUTE)
    file(SHA256 "${_path}" _h)
    string(APPEND _all "${_h}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_path}")
  endforeach()
  string(SHA256 _sum "${_all}")
  string(SUBSTRING "${_sum}" 0 16 _sum)
  set(${out} "${_sum}" PARENT_SCOPE)
endfunction()

# Files built into a block as one function: std::vector<std::span<const unsigned char>> kk::gui::<name>().
function(kk_embed_binary target name)
  set(src "${CMAKE_CURRENT_BINARY_DIR}/${name}_data.cpp")
  set(list "${CMAKE_CURRENT_BINARY_DIR}/${name}.list")
  string(REPLACE ";" "\n" text "${ARGN}")
  file(CONFIGURE OUTPUT "${list}" CONTENT "${text}\n")
  add_custom_command(OUTPUT "${src}"
    COMMAND "${CMAKE_COMMAND}" "-DOUT=${src}" "-DNAME=${name}" "-DLIST=${list}" -P "${PROJECT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
    DEPENDS ${ARGN} "${list}" "${PROJECT_SOURCE_DIR}/cmake/EmbedBinary.cmake"
    COMMENT "Embedding ${name}")
  target_sources(${target} PRIVATE "${src}")
endfunction()
