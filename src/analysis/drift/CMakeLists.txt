kk_block(LIBS fmt::fmt)

# The version of the analysis (CodeAnalyzer::version): the sources of the facts and of the rules, and the grammars.
file(GLOB KK_ANALYSIS_SOURCES CONFIGURE_DEPENDS ../facts/src/*.cpp ../cmake/src/*.cpp src/*.cpp)
kk_files_hash(KK_ANALYSIS_VERSION ${KK_ANALYSIS_SOURCES} "${PROJECT_SOURCE_DIR}/cmake/Dependencies.cmake")
set_source_files_properties(src/code_analyzer.cpp PROPERTIES COMPILE_DEFINITIONS KK_ANALYSIS_VERSION="${KK_ANALYSIS_VERSION}")
