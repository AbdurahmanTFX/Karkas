kk_block(LIBS fmt::fmt)

# The texts of templates/ are embedded into the library (9.7, 8.3).
set(_root "${PROJECT_SOURCE_DIR}/templates")
file(GLOB_RECURSE KK_TEMPLATE_FILES CONFIGURE_DEPENDS RELATIVE "${_root}"
     "${_root}/prompts/*" "${_root}/target/*" "${_root}/spec/*" "${_root}/evidence/*" "${_root}/roles/*")
# Of the library only its words and types: the blocks come from the internet (docs/adr/0116).
list(APPEND KK_TEMPLATE_FILES shop/types.ksl shop/words.ksl)
list(FILTER KK_TEMPLATE_FILES EXCLUDE REGEX "__pycache__")
list(SORT KK_TEMPLATE_FILES)
set(_abs "")
foreach(f IN LISTS KK_TEMPLATE_FILES)
  list(APPEND _abs "${_root}/${f}")
endforeach()
# doctest.h of this build goes into the binary too: target projects are built with it on any machine,
# offline, and no path of the build machine is compiled in (docs/adr/0047).
set(_doctest_h "${KK_DOCTEST_INCLUDE_DIR}/doctest/doctest.h")
if(KK_DOCTEST_INCLUDE_DIR AND EXISTS "${_doctest_h}")
  list(APPEND KK_TEMPLATE_FILES "vendor/doctest/doctest.h=${_doctest_h}")
  list(APPEND _abs "${_doctest_h}")
else()
  message(WARNING "doctest/doctest.h not found: Karkas will not carry it, target builds will look for doctest themselves")
endif()
set(_list "${CMAKE_CURRENT_BINARY_DIR}/kk_templates.list")
string(REPLACE ";" "\n" _list_text "${KK_TEMPLATE_FILES}")
file(CONFIGURE OUTPUT "${_list}" CONTENT "${_list_text}\n")
set(_out "${CMAKE_CURRENT_BINARY_DIR}/kk_templates.cpp")
add_custom_command(OUTPUT "${_out}"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${_out}" "-DROOT=${_root}"
          "-DLIST=${_list}" -P "${PROJECT_SOURCE_DIR}/cmake/EmbedFiles.cmake"
  DEPENDS ${_abs} "${_list}" "${PROJECT_SOURCE_DIR}/cmake/EmbedFiles.cmake"
  COMMENT "Embedding Karkas templates")
target_sources(kk_base_templates PRIVATE "${_out}")
