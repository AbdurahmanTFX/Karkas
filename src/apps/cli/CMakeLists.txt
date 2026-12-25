kk_program(karkas LIBS CLI11::CLI11 fmt::fmt nlohmann_json::nlohmann_json spdlog::spdlog)
# `karkas bench` finds its tasks in the sources it was built from; a package is for other computers and names no folder of this one.
set(_kk_sources "${PROJECT_SOURCE_DIR}")
if(KARKAS_STATIC_RUNTIME)
  set(_kk_sources "")
endif()
target_compile_definitions(karkas PRIVATE KARKAS_VERSION="${KARKAS_VERSION}" KK_SOURCE_DIR="${_kk_sources}")
