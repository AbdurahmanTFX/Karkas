# Several blocks at work together, by the group of the uppermost one: what a test of one block cannot show, because a leaf
# sees only the blocks its card names (docs/adr/0094). A test here may use what the blocks of its group use, apps
# everything. CTest: "integration.agents/<test case>", `ctest -L integration`.
get_property(blocks GLOBAL PROPERTY KK_BLOCKS)
foreach(group analysis guarantees edit build models agents apps)
  file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${group}/*_test.cpp")
  set(slow "")
  if(group STREQUAL "apps")
    set(slow "build: the reference project builds with the generated CMake, tests pass, probes are recorded"
             "shop: a node in C++ is built with the project and its cases pass (ADR 0096)")
  elseif(group STREQUAL "agents")
    set(slow "engine: real build - the ring wraparound bug is found by descent and fixed (stage 6/7 acceptance)")
  endif()
  kk_tests(integration.${group} SOURCES ${sources} LIBS kk_test_agents ${blocks} fmt::fmt nlohmann_json::nlohmann_json SLOW ${slow})
endforeach()
# A command as a person gives it: the program itself runs.
target_compile_definitions(kk_integration_apps_tests PRIVATE KK_KARKAS="$<TARGET_FILE:karkas>")
target_compile_definitions(kk_integration_apps_tests PRIVATE KK_SOURCES="${PROJECT_SOURCE_DIR}/src")
add_dependencies(kk_integration_apps_tests karkas)

# The window: its blocks need a display, what is tested here does not.
if(KARKAS_GUI)
  file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/apps.gui/*_test.cpp")
  kk_tests(integration.apps.gui SOURCES ${sources} LIBS kk_apps_gui_look kk_apps_gui_widgets kk_apps_gui_work_model kk_apps_gui_work_sessions)
  target_compile_definitions(kk_integration_apps_gui_tests PRIVATE KK_GUI_SOURCES="${PROJECT_SOURCE_DIR}/src/apps/gui" KK_KARKAS="$<TARGET_FILE:karkas>")
  add_dependencies(kk_integration_apps_gui_tests karkas)
endif()
