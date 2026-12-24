#pragma once
// The tools of an architect: cards and api/ headers within its scope (13.1).
#include <filesystem>
#include <map>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/prototype.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/index.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// Architect: writes cards and api/ headers within its scope (13.1).
class ArchitectToolHost final : public IToolHost {
 public:
  // scope "" = top level (design); otherwise the block being expanded.
  ArchitectToolHost(std::filesystem::path root, analysis::Index& idx, std::string scope, std::set<std::string> frozen);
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
  ToolOutcome write_card(const project::Schema& schema, const nlohmann::json& in);
  ToolOutcome write_api(const project::Schema& schema, const nlohmann::json& in);
  ToolOutcome propose(const nlohmann::json& in) const;
  ToolOutcome alternative(const nlohmann::json& in);
  ToolOutcome report(const project::Schema& schema, const nlohmann::json& in);
  // The prototype is kept, or each place it is not is explained (docs/adr/0035): why the report cannot be taken, "" when it can.
  std::string sketch_not_kept(const project::Schema& schema, const nlohmann::json& in);
  std::filesystem::path root_;
  analysis::Index& idx_;
  std::string scope_;
  std::set<std::string> frozen_;
  std::vector<std::string> written_;
  [[nodiscard]] bool may_write(const std::string& block) const;
  // Errors of the cards this run has to correct: in its scope, or not there before its first call.
  [[nodiscard]] std::vector<std::string> open_errors(const project::Schema& schema) const;
  std::optional<std::vector<std::string>> cards_;
  bool no_errors_ = false;
  std::optional<std::vector<project::Issue>> before_;  // the issues at the first call
  int refused_ = 0;                                 // reports refused because of errors
  // What the cards this run wrote leave unsaid (W14, docs/adr/0091): told once at the report.
  [[nodiscard]] std::vector<std::string> open_warnings(const project::Schema& schema) const;
  bool warned_ = false;
  std::optional<Sketch> sketch_;
  std::vector<std::string> alternatives_;
  std::map<std::string, std::string> map_;
  std::string deviations_;
};

}  // namespace kk::agents
