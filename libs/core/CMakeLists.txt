kk_add_library(core
  SOURCES src/text.cpp src/json_text.cpp src/ksl.cpp src/model.cpp src/schema.cpp src/validate.cpp
          src/paths.cpp src/project_files.cpp src/lang.cpp src/page.cpp src/config.cpp src/tickets.cpp src/cancel.cpp src/notes.cpp src/markdown.cpp src/compare.cpp
          src/platform.cpp src/editor.cpp src/win_process.cpp src/graph.cpp src/partition.cpp src/pins.cpp src/remarks.cpp src/team.cpp src/cluster.cpp src/now.cpp src/piece.cpp src/handed.cpp
  PUBLIC_DEPS fmt::fmt
  PRIVATE_DEPS tomlplusplus::tomlplusplus nlohmann_json::nlohmann_json)

kk_add_tests(core
  SOURCES tests/ksl_test.cpp tests/model_test.cpp tests/roundtrip_test.cpp
          tests/validate_test.cpp tests/text_test.cpp tests/paths_test.cpp tests/project_files_test.cpp tests/config_test.cpp tests/tickets_test.cpp tests/notes_test.cpp
          tests/markdown_test.cpp tests/platform_test.cpp tests/editor_test.cpp tests/lang_test.cpp tests/page_test.cpp tests/compare_test.cpp tests/graph_test.cpp tests/pins_test.cpp tests/remarks_test.cpp tests/team_test.cpp tests/cluster_test.cpp tests/now_test.cpp tests/piece_test.cpp tests/handed_test.cpp)
