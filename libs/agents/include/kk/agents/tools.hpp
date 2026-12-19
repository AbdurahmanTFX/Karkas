#pragma once
// Tool sets of the roles (9.3) and their execution.
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/prototype.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/agents/testing.hpp"
#include "kk/agents/types.hpp"
#include "kk/index/index.hpp"

namespace kk::agents {

// Tool definitions (input_schema JSON per appendix C).
Tool tool_def(std::string_view name);

// Orchestrator and navigator: schema queries only, no files (9.3).
struct SchemaCallbacks {
  std::function<std::string(const std::string& block, const std::string& question)> ask;
  std::function<std::string(const std::string& block)> run_tests;
  // Why a block may not be picked again in this run ("not_here: ..."), empty if it may: a
  // child that already answered is not sent the same ticket twice in one descent.
  std::function<std::string(const std::string& block)> excluded;
  // The blocks the human limited the ticket to (docs/adr/0034, 0072): dispatch and `next` name one of them
  // or a block inside one; none = the whole project.
  std::vector<std::string> limit;
  // Why the agent the human named for the request cannot take it at a block (docs/adr/0072), empty if it can.
  std::function<std::string(const std::string& block)> unfit;
  // Full check of a proposed KSL diff (the same as a worker's proposal); empty if it is fine.
  std::function<std::string(const std::string& diff)> check_change;
  // A feature's orchestrator may plan: dispatch / propose_change take `next` (ADR 0026).
  bool plans = false;
  // The orchestrator's removal_impact checks the code with it (nullptr: only the cards; ADR 0053).
  index::ICodeAnalyzer* analyzer = nullptr;
};

class SchemaToolHost final : public IToolHost {
 public:
  // `scope` = "root" for the orchestrator, the group id for a navigator.
  SchemaToolHost(index::Index& idx, Role role, std::string scope, SchemaCallbacks cb);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;

 private:
  index::Index& idx_;
  Role role_;
  std::string scope_;
  SchemaCallbacks cb_;
};

// Worker and tester inside the sandbox of one leaf (or group, for integration tests).
class LeafToolHost final : public IToolHost {
 public:
  LeafToolHost(Sandbox sandbox, Role role, ITestService& tests, std::vector<std::string> test_labels);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;
  [[nodiscard]] std::vector<std::string> reads() const override { return reads_; }
  [[nodiscard]] const std::set<std::string>& written() const { return written_; }
  [[nodiscard]] const std::string& last_test_text() const { return last_test_; }
  [[nodiscard]] bool api_written() const { return api_written_; }
  // Auto (ADR 0026): a worker's card diff is approved at once and the worker goes on in the same run
  // with the new card; an error (no Auto, the limit of the run) ends the run with the report as before.
  using ApproveNow = std::function<kk::Result<std::string>(const std::string& reason, const std::string& diff)>;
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

 private:
  ApproveNow approve_now_;
  bool approved_in_run_ = false;
  std::filesystem::path tool_root_;
  std::vector<std::string> pinned_tools_;
  bool prewrite_green_ = false;
  Sandbox sb_;
  Role role_;
  ITestService& tests_;
  std::vector<std::string> labels_;
  std::vector<std::string> reads_;
  std::set<std::string> written_;
  std::string last_test_;
  bool api_written_ = false;
  // Outside C/C++: the names this block reads and their maker does not give (D12, docs/adr/0091), told once at the report.
  [[nodiscard]] std::vector<std::string> unmet_names() const;
  std::optional<std::vector<std::string>> unmet_before_;  // before the first write
  bool names_told_ = false;
  bool whole_test_ = false;
};

// A group whose children are not designed yet: an error of the schema, but no mistake of the architect (13.1).
bool is_empty_group(const core::Issue& i);

// Architect: writes cards and api/ headers within its scope (13.1).
class ArchitectToolHost final : public IToolHost {
 public:
  // scope "" = top level (design); otherwise the block being expanded.
  ArchitectToolHost(std::filesystem::path root, index::Index& idx, std::string scope, std::set<std::string> frozen);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;
  [[nodiscard]] const std::vector<std::string>& written() const { return written_; }
  // With the human's prototype (docs/adr/0035): propose_alternative is offered and report(done)
  // is refused until the prototype is kept or each gap is explained.
  void set_sketch(Sketch s) { sketch_ = std::move(s); }
  // Work on cards that exist (docs/adr/0086): every card, or those of `blocks` and inside them, may be written; the ports
  // of a frozen block change through propose_change only, and its diff is checked in the run.
  void allow_cards(std::vector<std::string> blocks) { cards_ = std::move(blocks); }
  // A group without children counts as an error: a ticket cannot run with one, a design may end with one.
  void need_no_errors() { no_errors_ = true; }
  [[nodiscard]] const std::vector<std::string>& alternatives() const { return alternatives_; }  // "C-NNNN title"
  [[nodiscard]] const std::map<std::string, std::string>& sketch_map() const { return map_; }
  [[nodiscard]] const std::string& deviations() const { return deviations_; }

 private:
  std::filesystem::path root_;
  index::Index& idx_;
  std::string scope_;
  std::set<std::string> frozen_;
  std::vector<std::string> written_;
  [[nodiscard]] bool may_write(const std::string& block) const;
  // Errors of the cards this run has to correct: in its scope, or not there before its first call.
  [[nodiscard]] std::vector<std::string> open_errors(const core::Schema& schema) const;
  std::optional<std::vector<std::string>> cards_;
  bool no_errors_ = false;
  std::optional<std::vector<core::Issue>> before_;  // the issues at the first call
  int refused_ = 0;                                 // reports refused because of errors
  // What the cards this run wrote leave unsaid (W14, docs/adr/0091): told once at the report.
  [[nodiscard]] std::vector<std::string> open_warnings(const core::Schema& schema) const;
  bool warned_ = false;
  std::optional<Sketch> sketch_;
  std::vector<std::string> alternatives_;
  std::map<std::string, std::string> map_;
  std::string deviations_;
};

// Short question to a block (10.5): read-only tools + answer.
class AskToolHost final : public IToolHost {
 public:
  AskToolHost(index::Index& idx, const core::Schema& schema, std::string block);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;

 private:
  index::Index& idx_;
  std::string block_;
  bool leaf_ = false;
  std::optional<Sandbox> sb_;
};

// karkas adapt (docs/adr/0061): the architect makes an imported group meaningful. Agent mode: view, the
// block cards and read_file of the code of the blocks inside the group (read-only); direct mode: nothing but the
// terminal submit_adaptation (the context has what it needs).
class AdaptToolHost final : public IToolHost {
 public:
  AdaptToolHost(index::Index& idx, const core::Schema& schema, std::string group, bool direct);
  [[nodiscard]] std::vector<Tool> tools() const override;
  ToolOutcome call(const ToolCall& c) override;
  [[nodiscard]] std::vector<std::string> reads() const override { return reads_; }
  [[nodiscard]] const std::string& script() const { return script_; }
  [[nodiscard]] const std::string& guarantees() const { return guarantees_; }
  [[nodiscard]] const std::string& report() const { return report_; }

 private:
  index::Index& idx_;
  std::filesystem::path root_;
  std::string group_;  // "" = the top level
  bool direct_ = false;
  std::set<std::string> files_;  // project-relative files of the blocks inside the group
  std::vector<std::string> reads_;
  std::string script_, guarantees_, report_;
};

}  // namespace kk::agents
