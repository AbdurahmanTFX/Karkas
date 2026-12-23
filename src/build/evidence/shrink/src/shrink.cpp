#include "kk/build/shrink.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/rig.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

using Set = std::vector<std::size_t>;

Set without(const Set& all, const Set& some) {
  Set out;
  std::ranges::set_difference(all, some, std::back_inserter(out));
  return out;
}

std::vector<Set> cut(const Set& all, std::size_t parts) {
  std::vector<Set> out;
  std::size_t from = 0;
  for (std::size_t i = 0; i < parts; ++i) {
    const auto to = from + (all.size() - from) / (parts - i);
    out.emplace_back(all.begin() + static_cast<std::ptrdiff_t>(from), all.begin() + static_cast<std::ptrdiff_t>(to));
    from = to;
  }
  return out;
}

// A file that holds tests, by its folders and its name.
bool is_test(const std::string& file) {
  static const std::set<std::string, std::less<>> kFolders = {"test", "tests", "testing", "spec", "specs", "__tests__"};
  auto parts = base::split(file, '/');
  if (parts.empty()) return false;
  const auto name = base::to_lower(parts.back());
  parts.pop_back();
  if (std::ranges::any_of(parts, [](const std::string& p) { return kFolders.contains(base::to_lower(p)); })) return true;
  const auto stem = fs::path(name).stem().string();
  return stem.starts_with("test_") || stem.ends_with("_test") || stem.ends_with(".test") || stem.ends_with(".spec");
}

// Where a piece stands: its part, else its block, else its file.
std::string place_of(const guarantees::Assembly& a, const Piece& p) {
  const analysis::Unit* best = nullptr;
  std::size_t part = 0;
  int size = 0;
  std::set<std::size_t> of_file;
  std::string block;
  const auto& units = a.graph->units;
  for (std::size_t i = 0; i < units.size(); ++i) {
    for (const auto& at : units[i].at) {
      if (at.path != p.file) continue;
      of_file.insert(a.of_unit[i]);
      block = units[i].block;
      if (units[i].kind == "file" || at.to < p.from || at.from > p.to) continue;
      if (best == nullptr || at.to - at.from < size) {
        best = &units[i];
        part = a.of_unit[i];
        size = at.to - at.from;
      }
    }
  }
  if (best != nullptr) return a.parts[part].id();
  if (of_file.size() == 1) return a.parts[*of_file.begin()].id();
  if (!block.empty()) return block;
  std::string dir;  // a card, a test, a file that is gone: the block whose folder it lies in
  for (const auto& b : a.schema->blocks) {
    const auto rel = a.schema->block_dir(b.id).lexically_relative(a.schema->root).generic_string();
    if (rel.empty() || rel == "." || !p.file.starts_with(rel + "/") || rel.size() <= dir.size()) continue;
    dir = rel;
    block = b.id;
  }
  return block.empty() ? p.file : block;
}

// The copy of the project with only some pieces of the change in it. It gets all of them back at the end.
class Applied {
 public:
  Applied(fs::path tree, const Change& c) : tree_(std::move(tree)), change_(c), all_(c.pieces.size()) {
    std::iota(all_.begin(), all_.end(), std::size_t{0});
    for (const auto& [name, f] : c.files) there_[name] = f.after;
  }
  ~Applied() { (void)put(all_); }
  Applied(const Applied&) = delete;
  Applied& operator=(const Applied&) = delete;

  VoidResult put(const Set& pieces) {
    for (auto& [name, there] : there_) {
      auto text = text_with(change_, name, pieces);
      if (text == there) continue;
      const auto file = tree_ / name;
      if (!base::is_within(tree_, file.parent_path())) return fail("evidence", fmt::format("{} lies outside of the copy, a link leads there: it is not changed", name));
      std::error_code ec;
      if (text) {
        if (auto w = base::write_file(file, *text); !w) return w;
      } else {
        fs::remove(file, ec);
      }
      there = std::move(text);
    }
    return {};
  }

 private:
  fs::path tree_;
  const Change& change_;
  Set all_;
  std::map<std::string, std::optional<std::string>> there_;
};

constexpr std::string_view kUnstable = "evidence.unstable";

}  // namespace

Result<Shrunk> shrink(std::size_t count, const std::function<Result<Trial>(const Set&)>& test) {
  Shrunk out;
  std::map<Set, Trial> known;
  auto ask = [&](const Set& s) -> Result<Trial> {
    if (const auto it = known.find(s); it != known.end()) return it->second;
    auto r = test(s);
    ++out.runs;
    if (r) known.emplace(s, *r);
    return r;
  };
  Set all(count);
  std::iota(all.begin(), all.end(), std::size_t{0});
  const auto whole = ask(all);
  if (!whole) return std::unexpected(whole.error());
  if (*whole != Trial::Fails) {
    out.problem = *whole == Trial::Passes ? "it passes with the whole change" : "the project does not build with the whole change";
    return out;
  }
  const auto none = ask({});
  if (!none) return std::unexpected(none.error());
  if (*none == Trial::Fails) {
    out.problem = "it fails without the change too";
    return out;
  }
  for (std::size_t parts = 2; all.size() > 1;) {
    const auto pieces = cut(all, std::min(parts, all.size()));
    bool less = false;
    for (const bool rest : {false, true}) {  // one of them is enough; one of them is not needed
      for (const auto& p : pieces) {
        const auto s = rest ? without(all, p) : p;
        const auto r = ask(s);
        if (!r) return std::unexpected(r.error());
        if (*r != Trial::Fails) continue;
        parts = rest ? std::max<std::size_t>(pieces.size() - 1, 2) : 2;
        all = s;
        less = true;
        break;
      }
      if (less) break;
    }
    if (less) continue;
    if (pieces.size() == all.size()) break;
    parts = std::min(all.size(), pieces.size() * 2);
  }
  out.smallest = std::move(all);
  return out;
}

Result<FailingChange> smallest_failing_change(IRig& rig, const guarantees::Assembly& now, const Change& change, const std::string& test, const std::function<void(int, std::size_t)>& on_try) {
  FailingChange out;
  out.test = test;
  out.of = change.pieces.size();
  Set always, open;  // the changes of tests; what is looked through
  for (std::size_t i = 0; i < change.pieces.size(); ++i) (is_test(change.pieces[i].file) ? always : open).push_back(i);
  if (open.empty()) {
    out.problem = change.pieces.empty() ? "nothing changed" : "only tests changed";
    return out;
  }

  Applied copy(rig.tree(), change);
  std::map<Set, Trial> known;
  std::map<Set, std::string> said;
  auto attempt = [&](const Set& pieces) -> Result<Trial> {
    if (const auto it = known.find(pieces); it != known.end()) return it->second;
    if (base::cancel_requested()) return fail("cancelled", "stopped by the user");
    Set with = always;
    with.insert(with.end(), pieces.begin(), pieces.end());
    std::ranges::sort(with);
    if (auto p = copy.put(with); !p) return std::unexpected(p.error());
    ++out.runs;
    if (on_try) on_try(out.runs, pieces.size());
    const auto built = rig.build({test});
    if (!built) return std::unexpected(built.error());
    if (!built->ok) return known[pieces] = Trial::Unknown;
    const auto names = rig.tests();
    if (!names && !pieces.empty() && pieces.size() < open.size()) return known[pieces] = Trial::Unknown;  // half a change: code that cannot be loaded
    if (!names) return std::unexpected(names.error());
    if (std::ranges::find(*names, test) == names->end()) return known[pieces] = Trial::Unknown;
    const auto first = rig.run(test), second = rig.run(test);
    if (!first) return std::unexpected(first.error());
    if (!second) return std::unexpected(second.error());
    if (first->passed != second->passed) return fail(std::string(kUnstable), "the test is unstable: with the same code it passed once and failed once");
    if (!first->passed) said[pieces] = why_failed(*first, rig.tree());
    return known[pieces] = first->passed ? Trial::Passes : Trial::Fails;
  };
  // First whole blocks are left out, then pieces of those that remain.
  std::vector<Set> groups;
  std::map<std::string, std::size_t> group;
  for (const auto i : open) {
    const auto place = place_of(now, change.pieces[i]);
    const auto [it, is_new] = group.emplace(place.substr(0, place.find(':')), groups.size());
    if (is_new) groups.emplace_back();
    groups[it->second].push_back(i);
  }
  auto of = [](const std::vector<Set>& all, const Set& some) {
    Set s;
    for (const auto i : some) s.insert(s.end(), all[i].begin(), all[i].end());
    std::ranges::sort(s);
    return s;
  };
  Set left = open;
  for (const bool whole_blocks : {true, false}) {
    std::vector<Set> units = groups;
    if (!whole_blocks) {
      units.clear();
      for (const auto i : left) units.push_back({i});
    }
    const auto s = shrink(units.size(), [&](const Set& some) { return attempt(of(units, some)); });
    if (!s && s.error().code == kUnstable) {
      out.problem = s.error().message;
      return out;
    }
    if (!s) return std::unexpected(s.error());
    if (!s->problem.empty()) {
      out.problem = s->problem;
      return out;
    }
    left = of(units, s->smallest);
  }
  for (const auto i : left) {
    out.pieces.push_back(change.pieces[i]);
    const auto place = place_of(now, change.pieces[i]);
    if (std::ranges::find(out.parts, place) == out.parts.end()) out.parts.push_back(place);
  }
  std::ranges::sort(out.parts);
  out.contracts = contracts_between(now, out.parts);
  out.output = said[left];
  return out;
}

std::vector<std::string> contracts_between(const guarantees::Assembly& a, const std::vector<std::string>& parts) {
  std::vector<std::size_t> of;
  for (const auto& p : parts) {
    if (const auto at = a.find(p)) of.push_back(*at);
  }
  std::vector<std::string> out;
  std::set<std::pair<std::size_t, std::size_t>> said;
  auto among = [&](std::size_t p) { return std::ranges::find(of, p) != of.end(); };
  for (const auto& s : a.support) {
    if (!among(s.part)) continue;
    for (const auto& [by, give] : s.by) {
      if (by == s.part || !among(by)) continue;
      out.push_back(fmt::format("{} relies on {}.G{} {}", a.parts[s.part].id(), a.parts[by].id(), give->id, give->claim.str()));
      said.emplace(s.part, by);
    }
  }
  for (const auto x : of) {
    for (const auto y : of) {
      if (x == y || said.contains({x, y}) || !std::ranges::binary_search(a.parts[x].uses, y)) continue;
      std::set<std::string> names;
      for (const auto u : a.parts[x].units) {
        for (const auto& e : a.graph->out(u)) {
          if (a.of_unit[e.to] == y) names.insert(a.graph->units[e.to].name);
        }
      }
      out.push_back(fmt::format("{} uses {}: {}; no need of it says what it relies on", a.parts[x].id(), a.parts[y].id(), base::join(std::vector<std::string>(names.begin(), names.end()), ", ")));
    }
  }
  return out;
}

std::string to_text(const FailingChange& c) {
  if (!c.problem.empty()) return fmt::format("{}: {}\n", c.test, c.problem);
  auto out = fmt::format("{} fails with {} of the {} pieces of the change, and passes when one of them is left out ({} builds)\n", c.test, c.pieces.size(), c.of, c.runs);
  for (const auto& p : c.pieces) out += "  " + p.shown + "\n";
  out += "they stand in " + base::join(c.parts, ", ") + "\n";
  if (!c.contracts.empty()) out += "look first at what these parts promise each other:\n";
  for (const auto& x : c.contracts) out += "  " + x + "\n";
  if (!c.output.empty()) out += "with them it says:\n" + c.output + "\n";
  return out;
}

}  // namespace kk::build
