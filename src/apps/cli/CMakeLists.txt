kk_program(karkas LIBS CLI11::CLI11 fmt::fmt nlohmann_json::nlohmann_json spdlog::spdlog)
target_compile_definitions(karkas PRIVATE KARKAS_VERSION="${KARKAS_VERSION}" KK_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
