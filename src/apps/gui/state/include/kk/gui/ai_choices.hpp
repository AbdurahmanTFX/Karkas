#pragma once
// What an agent can be given to work with, as every list of the window shows it (docs/adr/0119): the models of one connection together, each
// of them once. Three AIs of the project with one key are one group of three models, not three lists of the same four.
#include <string>
#include <vector>

namespace kk::gui {

struct ModelChoice {
  std::string tier;                 // what a place writes down: "strong", "strong:claude-fable-5-1"
  std::string name;                 // "Opus 5.5"
  std::string note;                 // what the project has it for: "large tasks", or the names of its AIs; "" = nothing
  std::vector<std::string> tiers;   // every name in the project that means this line
  bool usable = true;               // false: the client of the project cannot run it
  [[nodiscard]] bool means(const std::string& name_of_tier) const;
};

struct ModelGroup {
  std::string title;  // "DeepSeek", "Claude Code"
  std::string lack;   // "not connected"; "" = nothing
  std::vector<ModelChoice> models;
};

}  // namespace kk::gui
