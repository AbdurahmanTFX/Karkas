kk_block(LIBS fmt::fmt nlohmann_json::nlohmann_json)

# The version the Hub client names in its requests (docs/adr/0062).
target_compile_definitions(kk_models_hub PRIVATE KARKAS_HUB_CLIENT_VERSION="${KARKAS_VERSION}")
