# Several blocks at work together, by the group of the uppermost one: what a test of one block cannot show, because a leaf
# sees only the blocks its card names (docs/adr/0093). A test here may use what the blocks of its group use, apps
# everything. CTest: "integration.agents/<test case>", `ctest -L integration`.
get_property(blocks GLOBAL PROPERTY KK_BLOCKS)
foreach(group analysis edit build models agents apps)
  file(GLOB sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${group}/*_test.cpp")
  set(slow "")
  if(group STREQUAL "apps")
    set(slow "build: the reference project builds with the generated CMake, tests pass, probes are recorded")
  elseif(group STREQUAL "agents")
    set(slow "engine: real build - the ring wraparound bug is found by descent and fixed (stage 6/7 acceptance)")
  endif()
  kk_tests(integration.${group} SOURCES ${sources} LIBS kk_test_agents ${blocks} fmt::fmt nlohmann_json::nlohmann_json SLOW ${slow})
endforeach()
