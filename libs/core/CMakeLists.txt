kk_add_library(core
  SOURCES src/text.cpp src/json_text.cpp src/ksl.cpp src/model.cpp src/schema.cpp src/validate.cpp
          src/paths.cpp src/project_files.cpp src/lang.cpp src/page.cpp src/config.cpp src/tickets.cpp src/cancel.cpp src/notes.cpp src/markdown.cpp src/compare.cpp
          src/platform.cpp src/editor.cpp src/win_process.cpp src/graph.cpp src/partition.cpp src/pins.cpp src/remarks.cpp src/team.cpp src/cluster.cpp src/now.cpp src/piece.cpp src/handed.cpp
  PUBLIC_DEPS fmt::fmt
  PRIVATE_DEPS tomlplusplus::tomlplusplus nlohmann_json::nlohmann_json)

file(GLOB tests CONFIGURE_DEPENDS tests/*.cpp)
kk_add_tests(core
  SOURCES ${tests})
