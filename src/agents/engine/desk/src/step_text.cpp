#include "kk/agents/step_text.hpp"

#include <algorithm>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"

namespace kk::agents {

std::string sget(const nlohmann::json& j, const char* k) {
  if (!j.contains(k) || j[k].is_null()) return {};
  if (j[k].is_string()) return j[k].get<std::string>();
  if (j[k].is_array()) {
    std::vector<std::string> parts;
    for (const auto& x : j[k]) parts.push_back(x.is_string() ? x.get<std::string>() : x.dump());
    return base::join(parts, ", ");
  }
  return j[k].dump();
}

std::vector<std::string> sarr(const nlohmann::json& j, const char* k) {
  std::vector<std::string> out;
  if (j.contains(k) && j[k].is_array()) {
    for (const auto& x : j[k]) {
      if (x.is_string()) out.push_back(x.get<std::string>());
    }
  }
  return out;
}

std::string shorten(std::string s, std::size_t n) {
  s = base::replace_all(std::move(s), "\n", " ");
  return s.size() <= n ? s : base::truncate_utf8(s, n - 3) + "...";
}

project::TrailEntry level_entry(int level, std::string role, std::vector<project::Attr> attrs) {
  project::TrailEntry e;
  e.type = project::TrailEntry::Type::Level;
  e.level = level;
  e.role = std::move(role);
  for (auto& a : attrs) {
    if (!a.value.empty()) e.attrs.push_back(std::move(a));
  }
  return e;
}

std::string issues_text(const std::vector<project::Issue>& issues) {
  std::string out;
  for (const auto& i : issues) out += i.str() + "\n";
  return out;
}

bool card_errors(const std::vector<project::Issue>& issues) {
  return std::any_of(issues.begin(), issues.end(), [](const project::Issue& i) { return i.severity == 'E' && !project::is_empty_group(i); });
}

}  // namespace kk::agents
