kk_block(LIBS fmt::fmt tomlplusplus::tomlplusplus)
if(KARKAS_TESTS)
  target_compile_definitions(kk_project_config PRIVATE KK_WITH_TESTS)  # the tests may switch the agents of Karkas on (docs/adr/0128)
endif()
