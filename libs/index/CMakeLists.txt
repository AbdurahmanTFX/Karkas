kk_add_library(index
  SOURCES src/code_files.cpp src/code_of.cpp src/code_tables.cpp src/db.cpp src/hash.cpp src/impact.cpp src/index.cpp src/now.cpp
          src/runs.cpp src/service_tables.cpp src/snapshot.cpp src/state.cpp src/update.cpp src/views.cpp src/watch.cpp
  PUBLIC_DEPS kk_core
  PRIVATE_DEPS ${KK_SQLITE_TARGET} kk_xxhash nlohmann_json::nlohmann_json spdlog::spdlog)

file(GLOB tests CONFIGURE_DEPENDS tests/*.cpp)
kk_add_tests(index
  SOURCES ${tests}
  SERIAL "perf: 40+ blocks, ~20k lines: full index < 2 s, unchanged update < 100 ms")
