#include "kk/project/roles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <optional>

#include "kk/base/paths.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"

namespace kk::project {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kFolder = ".karkas/roles";
constexpr std::string_view kComeWithKarkas[] = {"architect", "worker", "tester", "checker", "finder", "designer"};
constexpr std::size_t kMost = 64 * 1024;  // of a file
constexpr std::string_view kEdits[] = {"block", "tests", "cards", "none"};

bool is_name(std::string_view s) {
  const auto small = [](char c) { return c >= 'a' && c <= 'z'; };
  return !s.empty() && s.size() <= 40 && small(s.front()) &&
         std::ranges::all_of(s, [&](char c) { return small(c) || (c >= '0' && c <= '9') || c == '-' || c == '_'; });
}

// Other letters would be unreadable for everybody who gets the order.
bool is_utf8(std::string_view s) {
  for (std::size_t i = 0; i < s.size();) {
    const auto c = static_cast<unsigned char>(s[i++]);
    if (c == 0 || (c >= 0x80 && c < 0xC2) || c > 0xF4) return false;
    for (int more = c < 0x80 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3; more > 0; --more, ++i) {
      if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) return false;
    }
  }
  return true;
}

// The head between two lines "---", then the rules. What the head leaves out stays empty.
Result<Role> read_role(std::string_view name, std::string_view raw) {
  if (raw.size() > kMost) {
    return kk::fail("role", fmt::format("it has {} KB, a role has at most {}: a subagent reads all of it before it begins", (raw.size() + 1023) / 1024, kMost / 1024));
  }
  if (!is_utf8(raw)) return kk::fail("role", "it is no UTF-8 text, save it as UTF-8");
  Role r;
  r.name = name;
  auto text = base::replace_all(std::string(raw), "\r\n", "\n");
  if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3);
  // The rules stay as they were written: a list in a list and a piece of code have their indentation.
  std::string_view rest = text;
  const auto next = [&rest] {
    const auto line = rest.substr(0, rest.find('\n'));
    rest.remove_prefix(std::min(line.size() + 1, rest.size()));
    return line;
  };
  while (!rest.empty() && base::trim(rest.substr(0, rest.find('\n'))).empty()) next();
  if (base::trim(rest.substr(0, rest.find('\n'))) == "---") {
    next();
    while (true) {
      if (rest.empty()) return kk::fail("role", "the head begins with --- and does not end with one");
      const auto line = base::trim(next());
      if (line == "---") break;
      if (line.empty()) continue;
      const auto colon = line.find(':');
      const auto key = std::string(base::trim(line.substr(0, colon)));
      const auto value = colon == std::string_view::npos ? std::string() : std::string(base::trim(line.substr(colon + 1)));
      const auto k = base::to_lower(key);
      if (k == "for") r.what = value;
      else if (k == "base") r.base = value;
      else if (k == "edits") r.edits = value;
      else return kk::fail("role", fmt::format("a head has for, base and edits, not {}", key));
    }
  }
  while (!rest.empty() && base::trim(rest.substr(0, rest.find('\n'))).empty()) next();
  while (!rest.empty() && base::trim(rest.substr(rest.size() - 1)).empty()) rest.remove_suffix(1);
  if (!rest.empty()) r.text = std::string(rest) + "\n";
  if (r.text.empty() && r.base.empty()) return kk::fail("role", "it says nothing");
  if (!r.edits.empty() && !std::ranges::contains(kEdits, r.edits)) return kk::fail("role", fmt::format("edits is block, tests, cards or none, not {}", r.edits));
  return r;
}

const std::vector<Role>& those_of_karkas() {
  static const auto kAll = [] {
    std::vector<Role> out;
    for (const auto name : kComeWithKarkas) {
      if (auto r = read_role(name, base::templates::get(fmt::format("roles/{}.md", name)).value_or(""))) out.push_back(std::move(*r));
    }
    return out;
  }();
  return kAll;
}

const Role* in(const std::vector<Role>& roles, std::string_view name) {
  const auto it = std::ranges::find(roles, name, &Role::name);
  return it == roles.end() ? nullptr : &*it;
}

// The rules of the project: what each file says, or why it says nothing.
using Files = std::map<std::string, Result<Role>>;

Files files_of(const fs::path& root) {
  Files out;
  std::error_code ec;
  for (auto it = fs::directory_iterator(root / kFolder, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
    if (std::error_code no; !it->is_regular_file(no) || it->path().extension() != ".md") continue;
    const auto name = base::rel_str(root / kFolder, it->path());
    const auto stem = name.substr(0, name.size() - 3);
    const auto text = base::read_file(it->path());
    auto role = !is_name(stem) ? Result<Role>(kk::fail("role", "a role is named with small letters, digits, - and _"))
                : !text        ? Result<Role>(std::unexpected(text.error()))
                               : read_role(stem, *text);
    if (role) role->file = fmt::format("{}/{}", kFolder, name);
    out.emplace(stem, std::move(role));
  }
  return out;
}

// The role with the rules of those it stands on. `under`: the files on the way here.
Result<Role> whole(const Files& files, const std::string& name, std::vector<std::string> under = {}) {
  const auto it = files.find(name);
  const bool again = std::ranges::contains(under, name);
  // A file with the name of a role of Karkas may stand on that one.
  if (it == files.end() || (again && under.back() == name)) {
    if (const auto* r = in(those_of_karkas(), name)) return *r;
    if (it == files.end()) return kk::fail("role", fmt::format("there is no role {} to stand on", name));
  }
  if (again) return kk::fail("role", name == under.front() ? std::string("it stands on itself") : fmt::format("{}, on which it stands, stands on itself", name));
  if (!it->second || it->second->base.empty()) return it->second;
  Role r = *it->second;
  under.push_back(name);
  if (const auto b = files.find(r.base); b != files.end() && !b->second) return kk::fail("role", fmt::format("{}, on which it stands, is no role", r.base));
  const auto base = whole(files, r.base, under);
  if (!base) return base;
  r.text = r.text.empty() ? base->text : base->text + "\n" + r.text;
  if (r.what.empty()) r.what = base->what;
  if (r.edits.empty()) r.edits = base->edits;
  return r;
}

}  // namespace

Roles roles_of(const fs::path& root) {
  Roles out;
  out.all = those_of_karkas();
  for (const auto files = files_of(root); const auto& [name, file] : files) {
    auto r = file ? whole(files, name) : file;
    if (!r) {
      out.problems.push_back(fmt::format("{}/{}.md: {}", kFolder, name, r.error().message));
      out.broken.push_back(name);
      std::erase_if(out.all, [&name](const Role& role) { return role.name == name; });
      continue;
    }
    if (r->edits.empty()) r->edits = "block";
    if (r->what.empty()) {
      const auto first = std::string(base::trim(base::split(r->text, '\n').front()));
      r->what = std::string(base::trim(first.substr(std::min(first.find_first_not_of("# "), first.size()))));
    }
    const auto there = std::ranges::find(out.all, name, &Role::name);
    if (there != out.all.end()) *there = std::move(*r);
    else out.all.push_back(std::move(*r));
  }
  return out;
}

Result<Role> role_named(const fs::path& root, std::string_view name) {
  auto roles = roles_of(root);
  if (const auto* r = in(roles.all, name); r != nullptr) return *r;
  const auto file = fmt::format("{}/{}.md: ", kFolder, name);
  for (const auto& p : roles.problems) {
    if (p.starts_with(file)) return kk::fail("role", p);
  }
  std::vector<std::string> names;
  for (const auto& r : roles.all) names.push_back(r.name);
  return kk::fail("role", fmt::format("no role {}: {}", name, base::join(names, ", ")));
}

std::string role_text(const Role& r) {
  const std::string_view may = r.edits == "block"   ? "this block, its code and its tests."
                               : r.edits == "tests" ? "the tests of the block, nothing else."
                               : r.edits == "cards" ? "the cards, over kk_propose_change. No code."
                                                    : "nothing. A trial goes into a folder outside of the project.";
  return fmt::format(
      "You are a subagent with one task. The MCP server \"karkas\" is the map of this project: a tree of blocks, each with a card that says what it "
      "guarantees. Without the server the same in a terminal: `karkas view <block>`, `karkas code <block> <name>`, `karkas query locate <words>`, "
      "`karkas test <block>`, `karkas check`. kk_done is for the chat that gave you the task.\n\n"
      "Your role: {}, {}.\n{}\nYou may change: {}\n",
      r.name, r.what, r.text, may);
}

}  // namespace kk::project
