#pragma once
// Proposed schema changes .karkas/changes/C-NNNN.ksl (10.7) and their application.
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

// What a change does besides the cards, once it is approved (docs/adr/0123).
struct ChangeExtras {
  std::string lang;                  // the language a project in `lang auto` gets
  std::vector<std::string> folders;  // of nodes, where the code of its blocks lies
};

class ChangeStore {
 public:
  explicit ChangeStore(std::filesystem::path root) : root_(std::move(root)) {}
  Result<project::Change> create(std::string from, std::string reason, std::vector<project::DiffLine> diff, const ChangeExtras& with = {}) const;
  Result<project::Change> load(std::string_view id) const;
  Result<std::vector<project::Change>> list() const;
  // Refused for an approved change: its cards are written.
  VoidResult set_status(std::string_view id, std::string_view status) const;
  [[nodiscard]] std::filesystem::path file(std::string_view id) const;

 private:
  std::filesystem::path root_;
};

// Parses "+ ..."/"- ..."/"~ ..." lines (as written by agents) into diff lines.
Result<std::vector<project::DiffLine>> parse_diff(std::string_view text);

// Strips surrounding Markdown code fences and prepends "~ @block <own_block>" when a worker proposes
// "+ <card line>" / "- <card line>" lines for its own block without selecting @block first (bugs.txt 6).
std::string normalize_block_proposal(std::string_view prop, std::string_view own_block);

// Applies a diff to the cards on disk: "+ @block X" creates a card from the following
// "+" lines, "~ @block X" selects a card, then "+ line" appends and "- line" removes
// a matching line. Writes canonical cards and returns the files written. Nothing is
// written when the result does not parse or breaks the schema checks (E codes).
struct ApplyResult {
  std::vector<std::string> files;
  std::vector<project::Issue> issues;
};
Result<ApplyResult> apply_diff(const std::filesystem::path& root, const std::vector<project::DiffLine>& diff,
                                   const std::vector<std::string>& tolerate = {});

// The same checks as apply_diff without writing anything: the issues, and in `files` the
// cards that applying would write.
Result<ApplyResult> check_diff(const std::filesystem::path& root, const std::vector<project::DiffLine>& diff);

// Dry run of propose_change: the same parse and checks, nothing stored. Lets a worker's report
// be refused while the model can still correct the proposal in the same run.
Result<void> check_proposal(const std::filesystem::path& root, std::string_view diff_text);

// The diff with a `files` line added to every new block with code that has none, in a project whose blocks
// live in their own files (an imported project; docs/adr/0030). Unchanged in a project of Karkas's own.
std::string name_new_block_files(const std::filesystem::path& root, std::string_view diff_text);

// Parses an agent's diff, runs check_diff and stores it as a pending change C-NNNN. Refused
// (error listing the problems) when it breaks the schema checks or changes nothing, and when one that waits proposes the same.
Result<project::Change> propose_change(const std::filesystem::path& root, std::string from, std::string reason,
                                        std::string_view diff_text, const ChangeExtras& with = {});

// The functions a diff takes away or alters although other blocks call them: "cart:total is called by app, shop", "" = none. A change
// that is applied without a person (docs/adr/0123) stops here in a project with imported code.
std::string breaks_callers(const project::Schema& schema, const std::vector<project::DiffLine>& diff);

// A unified-diff-like text of the card changes, for showing before confirmation (14.6).
std::string preview_diff(const std::filesystem::path& root, const std::vector<project::DiffLine>& diff);

// The cards a diff would write (block id → canonical card text; "" when the card is removed),
// with nothing written: karkas-gui draws them as ghost blocks, ports and links (ADR 0021).
Result<std::map<std::string, std::string>> cards_after(const std::filesystem::path& root,
                                                           const std::vector<project::DiffLine>& diff);

}  // namespace kk::edit
