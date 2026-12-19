kk_add_library(code
  SOURCES src/analyzer.cpp src/cmake.cpp src/code_map.cpp src/cpp_facts.cpp src/drift.cpp src/gen.cpp src/gen_files.cpp src/handed.cpp src/import.cpp src/import_cards.cpp src/import_links.cpp src/import_modules.cpp src/import_purpose.cpp
          src/init.cpp src/lexical.cpp src/notes.cpp src/rules.cpp src/rules_calls.cpp
          src/rules_cards.cpp src/rules_files.cpp src/rules_references.cpp src/signature.cpp src/skeleton.cpp src/tags.cpp src/target_template.cpp src/team.cpp
  PUBLIC_DEPS kk_core kk_index
  PRIVATE_DEPS kk_runner kk_ts_cpp kk_ts_more kk_templates nlohmann_json::nlohmann_json)

kk_add_tests(code SOURCES tests/analyzer_test.cpp tests/lexical_test.cpp tests/polyglot_test.cpp tests/drift_test.cpp tests/gen_test.cpp tests/imported_test.cpp tests/import_test.cpp tests/init_test.cpp tests/notes_test.cpp tests/team_test.cpp tests/tags_test.cpp tests/web_test.cpp tests/handed_test.cpp DEPS kk_runner nlohmann_json::nlohmann_json
  SLOW "build: the reference project builds with the generated CMake, tests pass, probes are recorded")

# The version of the analysis (CodeAnalyzer::version): its sources and the grammars.
kk_files_hash(KK_ANALYSIS_VERSION
  src/analyzer.cpp src/cmake.cpp src/code_map.cpp src/cpp_facts.cpp src/handed.cpp src/lexical.cpp src/rules.cpp src/rules_calls.cpp
  src/rules_cards.cpp src/rules_files.cpp src/rules_references.cpp src/signature.cpp src/tags.cpp ${CMAKE_SOURCE_DIR}/cmake/Dependencies.cmake)
set_source_files_properties(src/analyzer.cpp PROPERTIES COMPILE_DEFINITIONS KK_ANALYSIS_VERSION="${KK_ANALYSIS_VERSION}")
