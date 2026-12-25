kk_block(LIBS fmt::fmt)

# The version of the checks of the formulas (code_analyzer): the sources they rest on. The index checks again with another one.
file(GLOB KK_FORMULA_SOURCES CONFIGURE_DEPENDS ../../analysis/units/src/*.cpp ../../project/words/src/*.cpp ../entail/src/*.cpp ../parts/src/*.cpp ../assembly/src/*.cpp src/*.cpp)
kk_files_hash(KK_FORMULA_VERSION ${KK_FORMULA_SOURCES})
set_source_files_properties(src/analyzer.cpp PROPERTIES COMPILE_DEFINITIONS KK_FORMULA_VERSION="${KK_FORMULA_VERSION}")
