#pragma once
// The roles a chat gives to its subagents (docs/adr/0126): who a subagent is, what it may change, what it has to give back.
// Six come with Karkas (templates/roles). A project adds its own in .karkas/roles/<name>.md, on top of another role or alone:
//
//   ---
//   for: checks every sum of money
//   base: tester
//   ---
//   Money is counted in whole cents. A float in a sum is a fault.
//
// Karkas starts nobody and names no model: that is the chat's to decide.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::project {

struct Role {
  std::string name;   // tester
  std::string what;   // when to take it, one line
  std::string edits;  // block | tests | cards | none: what it may change
  std::string text;   // its rules, those of the role it stands on first
  std::string base;   // the role of the project stands on this one, "" = on none
  std::string file;   // .karkas/roles/money.md, "" = comes with Karkas
};

struct Roles {
  std::vector<Role> all;              // those of Karkas first, then the project's by name
  std::vector<std::string> problems;  // files that are no role, each with the reason
  std::vector<std::string> broken;    // their names; a role of Karkas with such a name is not in `all`: the project's rules would be missing
};

Roles roles_of(const std::filesystem::path& root);
Result<Role> role_named(const std::filesystem::path& root, std::string_view name);
// What the subagent reads about itself: how it finds its way with Karkas, its rules, what it may change.
std::string role_text(const Role& r);

}  // namespace kk::project
