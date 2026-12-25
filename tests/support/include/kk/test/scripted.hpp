#pragma once
// Scripted model responses for agent tests (no network, no money): each send() takes the
// next scripted answer. Requests are recorded with their tier for assertions.
#include <deque>
#include <functional>
#include <mutex>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/build/testing.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"

namespace kk::test {

using json = nlohmann::json;

struct ScriptedModel {
  struct Call {
    std::string tier;
    models::Request req;
  };
  std::mutex mu;
  std::deque<std::function<models::Response(const models::Request&)>> script;
  std::vector<Call> calls;

  void then(std::function<models::Response(const models::Request&)> f);
  void tool(const std::string& name, const json& input, models::Usage u = {100, 20, 0, 0, 50});
  void text(const std::string& t);
  agents::ProviderFactory factory();
  // Text of everything sent in a request (system + messages) — for "no code" checks.
  static std::string request_text(const models::Request& r);
};

models::Response tool_response(const std::string& name, const json& input, models::Usage u = {100, 20, 0, 0, 50});

struct FakeTests final : build::ITestService {
  std::function<build::TestRun(const std::vector<std::string>&)> fn;
  std::vector<std::vector<std::string>> calls;
  std::vector<std::vector<std::string>> compile_calls;  // files of each compile_check (ADR 0028)
  std::vector<std::vector<std::string>> all_calls;      // blocks of each run of every test (ADR 0100); they are in `calls` too
  std::function<build::TestRun()> check_fn;  // the check of the whole project (ADR 0085); whole without it
  std::function<build::TestRun()> build_fn;  // a build without tests; "build ok" without it
  int checks = 0;
  std::mutex mu;
  kk::Result<build::TestRun> check_project() override;
  kk::Result<build::TestRun> build_and_test(const std::vector<std::string>& blocks, bool build_only) override;
  kk::Result<build::TestRun> compile_check(const std::vector<std::string>& files) override;
  kk::Result<build::TestRun> all_tests(const std::vector<std::string>& blocks) override;
};

project::Config test_config();

}  // namespace kk::test
