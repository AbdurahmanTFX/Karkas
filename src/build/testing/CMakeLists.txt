kk_block(LIBS fmt::fmt nlohmann_json::nlohmann_json spdlog::spdlog)

# Developer builds (with tests) may use the build tree's doctest; packages carry only the embedded copy, so
# no folder of the build machine is compiled into them (docs/adr/0047).
if(KARKAS_TESTS AND KK_DOCTEST_INCLUDE_DIR)
  target_compile_definitions(kk_build_testing PRIVATE KK_DOCTEST_INCLUDE_DIR="${KK_DOCTEST_INCLUDE_DIR}")
endif()
