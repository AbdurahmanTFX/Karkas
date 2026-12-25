// What two states of a project guarantee differently.
#include <fmt/format.h>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

namespace {

std::map<std::string, std::string> lines_of(const Assembly& a) {
  std::map<std::string, std::string> out;
  for (const auto& p : a.parts) {
    for (const auto* g : p.gives) out[p.block + ":" + g->ref()] = g->claim.str() + (g->inner ? " kind=impl" : "") + (g->trust == "code" ? "" : " src=" + g->trust);
    for (const auto* n : p.needs) out[p.block + ":" + n->ref()] = n->claim.str() + (n->by == "outside" ? " by=outside" : "");
  }
  return out;
}

bool is_met(Met m) { return m == Met::Given || m == Met::Named; }
bool is_open(Met m) { return m == Met::Nobody || m == Met::Broken; }

std::map<std::string, std::string> hashes_of(const Assembly& a) {
  std::map<std::string, std::string> out{{"", formula_of(a, "").hash}};
  std::set<std::string> scopes;
  for (const auto& p : a.parts) {
    if (!scopes.insert(p.block).second) continue;
    for (const auto& up : a.schema->ancestors(p.block)) scopes.insert(up);
  }
  for (const auto& s : scopes) out[s] = formula_of(a, s).hash;
  return out;
}

}  // namespace

Delta delta_of(const Assembly& before, const Assembly& after) {
  Delta d;
  const auto had = lines_of(before), has = lines_of(after);
  for (const auto& [ref, text] : had) {
    const auto it = has.find(ref);
    if (it == has.end()) d.lines.push_back({'-', ref, text, {}});
    else if (it->second != text) d.lines.push_back({'~', ref, text, it->second});
  }
  for (const auto& [ref, text] : has) {
    if (!had.contains(ref)) d.lines.push_back({'+', ref, {}, text});
  }
  std::ranges::sort(d.lines, {}, &Delta::Line::ref);

  std::map<std::string, std::string> gave;  // a need that was met → who met it
  std::set<std::string> was_open;
  for (const auto& s : before.support) {
    const auto ref = before.parts[s.part].block + ":" + s.need->ref();
    if (is_open(s.met)) was_open.insert(ref);
    std::vector<std::string> by;
    for (const auto& [part, g] : s.by) by.push_back(before.parts[part].block + ":" + g->ref());
    if (is_met(s.met)) gave[ref] = base::join(by, ", ");
  }
  std::set<std::string> open;
  for (const auto& s : after.support) {
    auto ref = after.parts[s.part].block + ":" + s.need->ref();
    if (!is_open(s.met) || was_open.contains(ref)) continue;
    const auto it = gave.find(ref);
    d.open.push_back({ref, s.need->claim.str(), it == gave.end() ? std::string() : it->second});
    open.insert(std::move(ref));
  }
  if (!open.empty()) d.shaken = after.lost([&](const std::string& ref) { return open.contains(ref); });

  if (!d.lines.empty() || !d.open.empty()) {
    const auto old_hashes = hashes_of(before), hashes = hashes_of(after);
    for (const auto& [scope, hash] : hashes) {
      const auto it = old_hashes.find(scope);
      if (!scope.empty() && (it == old_hashes.end() || it->second != hash)) d.scopes.push_back(scope);
    }
    for (const auto& [scope, _] : old_hashes) {
      if (!hashes.contains(scope)) d.scopes.push_back(scope);
    }
    std::ranges::sort(d.scopes);
  }
  for (const auto& b : behind(after)) d.behind.push_back(after.parts[b.part].id());
  return d;
}

std::string to_text(const Delta& d) {
  if (d.empty()) return "no guarantee changed\n";
  std::string out;
  for (const auto& l : d.lines) {
    if (l.sign == '~') out += fmt::format("~ {} {}  ->  {}\n", l.ref, l.before, l.after);
    else out += fmt::format("{} {} {}\n", l.sign, l.ref, l.sign == '+' ? l.after : l.before);
  }
  for (const auto& o : d.open) out += fmt::format("! {} needs {}, nobody gives it{}\n", o.ref, o.claim, o.was.empty() ? "" : " (it was " + o.was + ")");
  if (!d.shaken.empty()) out += "! rest on it: " + base::join(d.shaken, ", ") + "\n";
  if (!d.scopes.empty()) out += "say something else to the outside: " + base::join(d.scopes, ", ") + "\n";
  if (!d.behind.empty()) out += "code changed, formula not looked at: " + base::join(d.behind, ", ") + "\n";
  return out;
}

}  // namespace kk::guarantees
