#pragma once
// Two states of a project compared (ADR 0054): what a change did to the schema and to the issues of
// `karkas check`. `karkas check --base <ref>` compares the working tree with a commit, for a pull request.
#include <string>
#include <vector>

#include "kk/project/schema.hpp"

namespace kk::project {

struct BlockBrief {
  std::string id, kind, purpose;
};

// The lines a card lost and gained, canonical and without comments or hist lines.
struct CardDelta {
  std::string block;
  std::vector<std::string> removed, added;
};

struct SchemaDelta {
  std::vector<BlockBrief> added, removed;  // by id
  std::vector<CardDelta> changed;           // blocks in both whose cards differ, by id
  std::vector<std::string> links_added, links_removed;  // "call a -> b:fn", by text
  [[nodiscard]] bool empty() const;
};
SchemaDelta compare_schemas(const Schema& base, const Schema& head);

struct IssueDelta {
  std::vector<Issue> added;  // in head only: what the change brought
  std::vector<Issue> fixed;  // in base only (base's copy)
  std::vector<Issue> kept;   // in both (head's copy)
};
// Issues match by code, severity, block, message and file, not by line or column: a line moves when the
// code above it changes. Each one counts: a second issue of the same kind is a new one.
IssueDelta compare_issues(const std::vector<Issue>& base, const std::vector<Issue>& head);

struct CheckReport {
  std::size_t blocks = 0;
  std::vector<Issue> issues;  // of the working tree
  // With a base: the ref as given, its commit, and both comparisons.
  std::string base, base_commit;
  bool has_base = false;
  std::size_t base_errors = 0, base_warnings = 0;
  IssueDelta delta;
  SchemaDelta schema;
};
// The comment of a pull request: GitHub-flavoured Markdown, starting with the marker line
// "<!-- karkas-check -->" that finds the comment again. Lists are cut at a few dozen lines.
std::string check_markdown(const CheckReport& r);
// The same for a terminal (`karkas check --base`): the new and fixed issues in full, then the schema.
std::string check_delta_text(const CheckReport& r);

}  // namespace kk::project
