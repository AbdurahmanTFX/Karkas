kk_add_library(agents
  SOURCES src/sandbox.cpp src/header_contract.cpp src/loop.cpp src/types.cpp src/router.cpp src/testing.cpp src/changes.cpp src/edit.cpp src/bench.cpp src/brief.cpp src/mcp_turns.cpp src/launcher.cpp src/session_report.cpp src/api_edit.cpp src/build_files.cpp src/prototype.cpp src/run.cpp src/notes_agent.cpp src/requests.cpp src/repair.cpp
          src/tools/adapt_tools.cpp src/tools/architect_tools.cpp src/tools/ask_tools.cpp src/tools/leaf_files.cpp src/tools/leaf_tools.cpp src/tools/schema_tools.cpp src/tools/tool_answers.cpp src/tools/tool_defs.cpp
          src/engine/adapt.cpp src/engine/approve.cpp src/engine/architect.cpp src/engine/ask.cpp src/engine/context.cpp src/engine/design.cpp src/engine/desk.cpp src/engine/engine.cpp src/engine/implement.cpp src/engine/step_text.cpp src/engine/tester.cpp src/engine/ticket.cpp src/engine/ticket_build.cpp src/engine/ticket_changes.cpp src/engine/ticket_decide.cpp src/engine/ticket_leaf.cpp src/engine/ticket_plan.cpp src/engine/ticket_run.cpp src/engine/ticket_tests.cpp src/engine/used_declarations.cpp src/engine/whole.cpp src/engine/worker.cpp src/engine/worker_api.cpp
  PUBLIC_DEPS kk_core kk_index kk_code kk_runner kk_llm kk_metrics
  PRIVATE_DEPS kk_templates nlohmann_json::nlohmann_json spdlog::spdlog)
# Developer builds (with tests) may use the build tree's doctest; packages carry only the embedded copy, so
# no folder of the build machine is compiled into them (docs/adr/0047).
if(KARKAS_TESTS AND KK_DOCTEST_INCLUDE_DIR)
  target_compile_definitions(kk_agents PRIVATE KK_DOCTEST_INCLUDE_DIR="${KK_DOCTEST_INCLUDE_DIR}")
endif()

kk_add_tests(agents
  SOURCES tests/scripted.cpp tests/router_test.cpp tests/testing_test.cpp tests/brief_test.cpp tests/sandbox_test.cpp tests/imported_test.cpp tests/loop_test.cpp tests/engine_test.cpp tests/changes_test.cpp tests/edit_test.cpp tests/bench_test.cpp tests/mcp_mode_test.cpp tests/sessions_test.cpp tests/economy_test.cpp tests/build_files_test.cpp tests/scope_test.cpp tests/prototype_test.cpp tests/run_test.cpp tests/notes_agent_test.cpp tests/impact_test.cpp tests/adapt_test.cpp tests/requests_test.cpp tests/repair_test.cpp tests/api_from_card_test.cpp tests/ticket_finish_test.cpp tests/flat_blocks_test.cpp tests/card_errors_test.cpp tests/one_session_test.cpp
  DEPS nlohmann_json::nlohmann_json kk_templates
  SLOW "engine: real build - the ring wraparound bug is found by descent and fixed (stage 6/7 acceptance)"
       "bench: method C on S3 runs the pipeline, builds and runs the hidden tests (scripted model)"
       "bench: method B on S3 with a subscription prepares Karkas and hides the API key (fake claude)")
