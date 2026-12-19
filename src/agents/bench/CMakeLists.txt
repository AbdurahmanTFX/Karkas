kk_block(LIBS fmt::fmt nlohmann_json::nlohmann_json
         TEST_LIBS kk_test_agents
         SLOW "bench: method C on S3 runs the pipeline, builds and runs the hidden tests (scripted model)"
              "bench: method B on S3 with a subscription prepares Karkas and hides the API key (fake claude)")
