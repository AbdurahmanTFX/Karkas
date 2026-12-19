kk_block(LIBS fmt::fmt nlohmann_json::nlohmann_json spdlog::spdlog ${KK_SQLITE_TARGET}
         SERIAL "perf: 40+ blocks, ~20k lines: full index < 2 s, unchanged update < 100 ms")
