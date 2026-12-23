#include "kk/agents/reading_tools.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/schema.hpp"
#include "tool_answers.hpp"

namespace kk::agents {

namespace {

constexpr std::array<std::string_view, 3> kReading = {"read_file", "list_dir", "grep"};

// The leaf tools need a service for build and test, which are not offered here.
struct NoTests final : build::ITestService {
  Result<build::TestRun> build_and_test(const std::vector<std::string>&, bool) override { return kk::fail("tools", "nothing is built here"); }
};

class ReadingTools final : public IToolHost {
 public:
  explicit ReadingTools(const project::Schema& schema) : files_(Sandbox::project_wide(schema, {}, {}, {}, false), Role::Worker, none_, {}) {}

  [[nodiscard]] std::vector<Tool> tools() const override {
    auto all = files_.tools();
    std::erase_if(all, [](const Tool& t) { return !std::ranges::contains(kReading, t.name); });
    return all;
  }
  ToolOutcome call(const ToolCall& c) override { return std::ranges::contains(kReading, c.name) ? files_.call(c) : err("unknown tool " + c.name); }
  [[nodiscard]] std::vector<std::string> reads() const override { return files_.reads(); }

 private:
  NoTests none_;
  LeafToolHost files_;
};

}  // namespace

std::unique_ptr<IToolHost> reading_tools(const project::Schema& schema) { return std::make_unique<ReadingTools>(schema); }

}  // namespace kk::agents
