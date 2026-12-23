# The nodes of the shop (templates/shop, docs/adr/0096) run their own cases: the C++ of all of them in one program, Python and
# JavaScript where the computer has the interpreter. CTest: "nodes/cache.G1 a value that was put comes back", "nodes.python/cache",
# "nodes.javascript/cache"; `ctest -L nodes`.
set(shop "${PROJECT_SOURCE_DIR}/templates/shop")
file(GLOB sources CONFIGURE_DEPENDS "${shop}/*/cpp/impl/*.cpp" "${shop}/*/cpp/tests/contract/*_test.cpp")
file(GLOB apis CONFIGURE_DEPENDS LIST_DIRECTORIES true "${shop}/*/cpp/api")
kk_tests(nodes SOURCES ${sources})
target_include_directories(kk_nodes_tests PRIVATE ${apis})

find_package(Python3 3.10 COMPONENTS Interpreter QUIET)
find_program(KK_NODE node)
foreach(language python javascript)
  if(language STREQUAL "python")
    set(command "${Python3_EXECUTABLE}" -B)  # no __pycache__ beside the sources
  else()
    set(command "${KK_NODE}" --test)
  endif()
  if(NOT (language STREQUAL "python" AND Python3_FOUND) AND NOT (language STREQUAL "javascript" AND KK_NODE))
    message(STATUS "nodes: no ${language} here, its cases are not run")
    continue()
  endif()
  file(GLOB cases CONFIGURE_DEPENDS "${shop}/*/${language}/tests/unit/*")
  foreach(file IN LISTS cases)
    string(REGEX REPLACE "^.*/templates/shop/([^/]+)/.*$" "\\1" node "${file}")
    add_test(NAME "nodes.${language}/${node}" COMMAND ${command} "${file}" WORKING_DIRECTORY "${CMAKE_BINARY_DIR}")
    set_tests_properties("nodes.${language}/${node}" PROPERTIES LABELS "nodes;nodes.${language}" TIMEOUT 60)
  endforeach()
endforeach()
