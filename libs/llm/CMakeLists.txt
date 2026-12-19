kk_add_library(llm
  SOURCES src/anthropic.cpp src/client_config.cpp src/clients.cpp src/connect_api.cpp src/connect_client.cpp
          src/discover.cpp src/discover_clients.cpp src/factory.cpp src/health.cpp src/http.cpp src/hub.cpp
          src/machine.cpp src/mcp_bridge.cpp src/mcp_queue.cpp src/openai.cpp src/presets.cpp src/provider.cpp
          src/toml_text.cpp src/turn_json.cpp src/types.cpp
  PUBLIC_DEPS kk_core
  PRIVATE_DEPS CURL::libcurl nlohmann_json::nlohmann_json spdlog::spdlog)

kk_add_tests(llm SOURCES tests/catalog_test.cpp tests/client_test.cpp tests/connect_test.cpp tests/discover_test.cpp tests/factory_test.cpp tests/health_test.cpp tests/hub_test.cpp tests/queue_test.cpp DEPS nlohmann_json::nlohmann_json)

# The version the Hub client names in its requests (docs/adr/0062).
target_compile_definitions(kk_llm PRIVATE KARKAS_HUB_CLIENT_VERSION="${KARKAS_VERSION}")
