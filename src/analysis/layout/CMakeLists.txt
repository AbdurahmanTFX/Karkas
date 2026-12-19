kk_block(LIBS fmt::fmt nlohmann_json::nlohmann_json)

if(GRAPHVIZ_FOUND)
  target_link_libraries(kk_analysis_layout PRIVATE PkgConfig::GRAPHVIZ)
  target_compile_definitions(kk_analysis_layout PRIVATE KK_HAVE_GRAPHVIZ=1)
endif()
