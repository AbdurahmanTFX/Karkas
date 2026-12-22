#pragma once
// Where in the project is what a task asks for (docs/adr/0095): formulas are compared, no code is read and no model is asked.
#include <cstddef>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "kk/guarantees/entail.hpp"
#include "kk/guarantees/task.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::guarantees {

struct Offer {
  std::string id;  // G2
  project::Claim claim;
  bool inner = false;   // kind=impl: how it works inside
  std::string trust = "code";
};
struct Demand {
  std::string id;  // A1
  project::Claim claim;
  std::vector<std::string> met_by;  // subjects known to supply it; empty = looked up by the claim
};

// What the search ranks: a part of a block with its formula.
struct Subject {
  std::string id;     // "lib.decompress:sequences"
  std::string block;
  std::string title;  // what the block is for
  std::string state;  // carded | verified | human | stub | fog
  std::vector<std::string> defines, implements;
  std::vector<Offer> gives;
  std::vector<Demand> needs;
};

struct Hit {
  project::Claim need;
  std::string rule;  // the rule of the project that asks for it; "" = the task itself
  Offer via;
  Level level = Level::Exact;
  Guard guard;
  double value = 0;
};
struct Row {
  std::size_t subject = 0;
  double score = 0;
  std::string level;               // exact | plugin | guarded | partial | conv (only what rules expect)
  std::size_t first = 0, last = 0;  // the places it shares with its equals
  std::string trust;
  std::vector<Hit> hits;           // one a requirement, in their order
  std::vector<std::string> given;  // what the task calls given and this one gives
};
struct Dropped {
  std::string subject, reason;
};
struct Supply {
  std::string subject;  // who gives it
  std::string to;       // who needs it
  Demand need;
  std::string via;      // G2
  Level level = Level::Exact;
};
struct AppliedRule {
  std::string id;
  std::vector<project::Claim> added;
};

struct SearchResult {
  std::string profile;
  Task task;
  std::vector<AppliedRule> rules;
  std::vector<Dropped> dropped;
  std::vector<Row> rows;                        // best first
  std::vector<std::vector<std::size_t>> homes;  // the smallest sets of subjects that cover every need
  std::vector<Supply> closure;                  // who supplies what the found ones rest on
  std::vector<project::Claim> uncovered;        // needs nobody gives, not even together
  std::size_t subjects = 0, live = 0;
  bool cut = false;                             // the search for homes was stopped by its limit
};

SearchResult search(const project::Words& words, const std::vector<Subject>& subjects, const Task& task, const Profile& p = Profile::v11());

struct ShowOptions {
  std::size_t top = 12;  // rows; a tie at the end is shown whole up to twice as many
};
// One line a row, about 40 tokens each.
std::string to_text(const SearchResult& r, const std::vector<Subject>& subjects, const ShowOptions& o = {});
// Why this subject answers the task or does not: each requirement with the claim that answers it, or the one that comes nearest and
// what stands in its way.
std::string why_text(const project::Words& words, const std::vector<Subject>& subjects, const Task& task, std::size_t subject, const Profile& p = Profile::v11());
// karkas.spec.search/1
nlohmann::json to_json(const SearchResult& r, const std::vector<Subject>& subjects, const ShowOptions& o = {});

}  // namespace kk::guarantees
