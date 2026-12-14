kk_add_library(llm
  SOURCES src/http.cpp src/provider.cpp src/anthropic.cpp src/openai.cpp src/mcp_bridge.cpp src/discover.cpp src/hub.cpp
  PUBLIC_DEPS kk_core
  PRIVATE_DEPS CURL::libcurl nlohmann_json::nlohmann_json spdlog::spdlog)

kk_add_tests(llm SOURCES tests/llm_test.cpp DEPS nlohmann_json::nlohmann_json)

# The version the Hub client names in its requests (docs/adr/0062).
target_compile_definitions(kk_llm PRIVATE KARKAS_HUB_CLIENT_VERSION="${KARKAS_VERSION}")
