#pragma once
// The tools of a worker and a tester: the files of one block, its build and its tests.
#include <cstddef>
#include <filesystem>
#include <functional>
#include <map>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/sandbox.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/build/testing.hpp"

namespace kk::agents {

// Worker and tester inside the sandbox of one leaf (or group, for integration tests).
class LeafToolHost final : public IToolHost {
 public:
  LeafToolHost(Sandbox sandbox, Role role, build::ITestService& tests, std::vector<std::string> test_labels);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;
  [[nodiscard]] std::vector<std::string> reads() const override { return reads_; }
  [[nodiscard]] const std::set<std::string>& written() const { return written_; }
  [[nodiscard]] const std::string& last_test_text() const { return last_test_; }
  [[nodiscard]] bool api_written() const { return api_written_; }
  // The code this run took out of the project, one line a file: how much, what it was, where the file is kept as it was (bugs.txt 33).
  [[nodiscard]] std::vector<std::string> removed() const;
  // Auto (ADR 0026): a worker's card diff is approved at once and the worker goes on in the same run
  // with the new card; an error (no Auto, the limit of the run) ends the run with the report as before.
  using ApproveNow = std::function<Result<std::string>(const std::string& reason, const std::string& diff)>;
  void set_approve_now(ApproveNow fn) { approve_now_ = std::move(fn); }
  [[nodiscard]] bool approved_in_run() const { return approved_in_run_; }
  // Pinned tools (docs/adr/0068): project commands the people responsible for the block let its agents run
  // (relative paths); run_tool appears only with at least one. `root` is where they run.
  void set_pinned_tools(std::filesystem::path root, std::vector<std::string> tools) {
    tool_root_ = std::move(root);
    pinned_tools_ = std::move(tools);
  }
  // Feature tickets skip a reflexive build()/test() before the worker's first write (bugs.txt 4).
  void set_prewrite_green(bool v) { prewrite_green_ = v; }
  // The agent that puts a program together (docs/adr/0092): a report without a test that runs its real blocks together is
  // refused once.
  void want_whole_test() { whole_test_ = true; }
  // The repair of a bug (docs/adr/0100): a report that leaves a part of it in the agent's own block is refused once.
  void want_whole_repair() { whole_repair_ = true; }
  // The guarantees over the code this run changed (docs/adr/0095): `said` is the `formula` of the report, null when it has none.
  // The answer is what the agent still has to say of them, "" when nothing is open; it is asked two times at most.
  using Formulas = std::function<std::string(const nlohmann::json& said)>;
  void set_formulas(Formulas fn) { formulas_ = std::move(fn); }

 private:
  // One method per tool; `in` is the parsed input of the call.
  ToolOutcome run_tool(const nlohmann::json& in) const;
  ToolOutcome read_file(const nlohmann::json& in);
  ToolOutcome list_dir(const nlohmann::json& in) const;
  ToolOutcome grep(const nlohmann::json& in);
  ToolOutcome write_file(const nlohmann::json& in, bool edit);
  ToolOutcome build_or_test(bool only_build);
  ToolOutcome check_whole(bool only_build);
  ToolOutcome report(const nlohmann::json& in);
  // Why the write of `content` would break the api/ of the block, "" when it may be written.
  [[nodiscard]] std::string contract_broken(const std::filesystem::path& file, const std::string& content) const;
  // Code that a write takes out of a file and that no other file of the project has.
  struct Loss {
    std::size_t lines = 0;
    std::string names;  // the types and functions among them, the first ones
  };
  [[nodiscard]] Loss lost_code(const std::filesystem::path& file, const std::string& before, const std::string& after) const;
  // Keeps the file as this run found it; the path of the copy from the project root, "" when it could not be written.
  [[nodiscard]] std::string keep_copy(const std::filesystem::path& file, const std::string& text) const;
  // Why the report cannot be taken for its `left` entries, "" when they are fine.
  [[nodiscard]] std::string left_problem(const nlohmann::json& in) const;
  // The agent's own blocks its `left` names.
  [[nodiscard]] std::string left_of_its_own(const nlohmann::json& in) const;
  // needs_contract_change: what the proposal comes to in this run; nullopt: the report ends the run as it is.
  std::optional<ToolOutcome> take_proposal(const nlohmann::json& in);

  ApproveNow approve_now_;
  Formulas formulas_;
  int formulas_asked_ = 0;
  bool approved_in_run_ = false;
  std::filesystem::path tool_root_;
  std::vector<std::string> pinned_tools_;
  bool prewrite_green_ = false;
  Sandbox sb_;
  Role role_;
  build::ITestService& tests_;
  std::vector<std::string> labels_;
  std::vector<std::string> reads_;
  std::set<std::string> written_;
  struct Shrunk {
    std::string before;   // the file as this run found it
    bool asked = false;   // the agent was told once what would be lost
    std::string copy;     // where it is kept
    Loss loss;
  };
  std::map<std::string, Shrunk> found_;  // by display path: the code files this run wrote to
  std::string last_test_;
  bool api_written_ = false;
  // Outside C/C++: the names this block reads and their maker does not give (D12, docs/adr/0091), told once at the report.
  [[nodiscard]] std::vector<std::string> unmet_names() const;
  std::optional<std::vector<std::string>> unmet_before_;  // before the first write
  bool names_told_ = false;
  bool whole_test_ = false;
  bool whole_repair_ = false;
};

}  // namespace kk::agents
