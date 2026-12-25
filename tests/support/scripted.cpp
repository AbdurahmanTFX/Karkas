#include "kk/test/scripted.hpp"

#include <fmt/format.h>

#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/build/testing.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"

namespace kk::test {

namespace {

struct Provider final : models::IProvider {
  ScriptedModel& m;
  std::string tier;
  Provider(ScriptedModel& model, std::string t) : m(model), tier(std::move(t)) {}
  kk::Result<models::Response> send(const models::Request& req) override {
    std::lock_guard lk(m.mu);
    m.calls.push_back({tier, req});
    if (m.script.empty()) return kk::fail("script", "script exhausted");
    auto f = std::move(m.script.front());
    m.script.pop_front();
    return f(req);
  }
  kk::Result<std::int64_t> count_tokens(const models::Request&) override { return 0; }
  [[nodiscard]] std::string name() const override { return "anthropic"; }
};

int g_id = 0;

}  // namespace

models::Response tool_response(const std::string& name, const json& input, models::Usage u) {
  models::Response r;
  r.stop_reason = "tool_use";
  models::ContentBlock b;
  b.type = models::ContentBlock::Type::ToolUse;
  b.id = fmt::format("toolu_{}", ++g_id);
  b.name = name;
  b.input_json = input.dump();
  r.content.push_back(b);
  r.usage = u;
  return r;
}

void ScriptedModel::then(std::function<models::Response(const models::Request&)> f) {
  std::lock_guard lk(mu);
  script.push_back(std::move(f));
}

void ScriptedModel::tool(const std::string& name, const json& input, models::Usage u) {
  then([=](const models::Request&) { return tool_response(name, input, u); });
}

void ScriptedModel::text(const std::string& t) {
  then([=](const models::Request&) {
    models::Response r;
    r.stop_reason = "end_turn";
    r.content.push_back(models::ContentBlock::make_text(t));
    r.usage = {10, 5, 0, 0, 0};
    return r;
  });
}

agents::ProviderFactory ScriptedModel::factory() {
  return [this](const std::string& tier) -> kk::Result<std::unique_ptr<models::IProvider>> {
    return std::unique_ptr<models::IProvider>(std::make_unique<Provider>(*this, tier));
  };
}

std::string ScriptedModel::request_text(const models::Request& r) {
  std::string out;
  for (const auto& b : r.system) out += b.text + "\n";
  for (const auto& m : r.messages) {
    for (const auto& b : m.content) out += b.text + b.input_json + "\n";
  }
  return out;
}

kk::Result<build::TestRun> FakeTests::compile_check(const std::vector<std::string>& files) {
  std::lock_guard lk(mu);
  compile_calls.push_back(files);
  return build::TestRun{true, true, "", {}, "compile check ok\n"};
}

kk::Result<build::TestRun> FakeTests::all_tests(const std::vector<std::string>& blocks) {
  {
    std::lock_guard lk(mu);
    all_calls.push_back(blocks);
  }
  return build_and_test(blocks, false);
}

kk::Result<build::TestRun> FakeTests::check_project() {
  std::lock_guard lk(mu);
  ++checks;
  if (check_fn) return check_fn();
  return build::TestRun{true, true, "", {}, "tests ok\n"};
}

kk::Result<build::TestRun> FakeTests::build_and_test(const std::vector<std::string>& blocks, bool build_only) {
  std::lock_guard lk(mu);
  calls.push_back(blocks);
  if (build_only && blocks.empty() && check_fn) return check_fn();  // the repair agent's build()
  if (build_only) return build_fn ? build_fn() : build::TestRun{true, true, "", {}, "build ok\n"};
  if (fn) return fn(blocks);
  return build::TestRun{true, true, "", {}, "tests ok\n"};
}

project::Config test_config() {
  project::Config c;
  for (const auto& [tier, model] : std::vector<std::pair<std::string, std::string>>{
           {"strong", "m-strong"}, {"medium", "m-medium"}, {"cheap", "m-cheap"}}) {
    project::ModelTier t;
    t.provider = "anthropic";
    t.model = model;
    t.fallbacks = "off";
    c.models[tier] = t;
  }
  c.prices["m-strong"] = {4.0, 20.0, 0.2, -1, -1};
  c.prices["m-medium"] = {2.0, 10.0, -1, -1, -1};
  c.prices["m-cheap"] = {0.1, 0.5, -1, -1, -1};
  c.max_steps_worker = 8;
  c.max_steps_tester = 8;
  // Scripted workers report done without writing files; the check has its own tests (ADR 0031).
  c.done_needs_change = false;
  c.max_steps_navigator = 4;
  c.max_steps_orchestrator = 4;
  c.max_steps_architect = 12;
  c.self_tune = false;
  c.one_session_blocks = 0;  // an agent per block; one for all has its own tests (ADR 0092)
  c.ask_code_bytes = 0;  // an ask goes to the agent of the block; the answer by its code has its own test (ADR 0088)
  // No designer: a browser of the machine would take part in the tests; the designer has its own (ADR 0093).
  c.designer_on = false;
  return c;
}

}  // namespace kk::test
