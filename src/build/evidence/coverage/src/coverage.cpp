#include "kk/build/coverage.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/rig.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::string hash_of(const fs::path& file) {
  const auto text = base::read_file(file);
  return text ? base::xxh3_hex(*text) : std::string();
}

// The function each line of the project stands in.
class Lines {
 public:
  explicit Lines(const analysis::UnitGraph& g) : graph_(g) {
    for (std::size_t i = 0; i < g.units.size(); ++i) {
      if (g.units[i].kind == "file") continue;
      for (const auto& at : g.units[i].at) {
        if (!at.prototype) of_[at.path].push_back({at.from, at.to, i});
      }
    }
    for (const auto& u : g.units) {
      for (const auto& at : u.at) known_.insert(at.path);
    }
  }

  TestFacts facts(const std::string& name, const TestRan& ran, const std::vector<std::string>& scripts, const fs::path& tree) const {
    TestFacts out;
    out.name = name;
    out.passed = ran.passed;
    for (const auto& f : scripts) {
      if (!known_.contains(f) && !ran.lines.contains(f)) out.files.push_back({f, hash_of(tree / f)});
    }
    std::map<std::size_t, int> count;
    for (const auto& [file, lines] : ran.lines) {
      if (!known_.contains(file)) {
        out.files.push_back({file, hash_of(tree / file), lines});
        continue;
      }
      const auto spans = of_.find(file);
      if (spans == of_.end()) continue;
      for (const int line : lines) {
        const Span* best = nullptr;  // a method, not the class around it
        for (const auto& s : spans->second) {
          if (line >= s.from && line <= s.to && (best == nullptr || s.to - s.from < best->to - best->from)) best = &s;
        }
        if (best != nullptr) ++count[best->unit];
      }
    }
    for (const auto& [i, n] : count) out.units.push_back({graph_.units[i].block, graph_.units[i].name, n, graph_.units[i].hash});
    std::ranges::sort(out.units, [](const Covered& a, const Covered& b) { return std::tie(a.block, a.unit) < std::tie(b.block, b.unit); });
    return out;
  }

 private:
  struct Span {
    int from, to;
    std::size_t unit;
  };
  const analysis::UnitGraph& graph_;
  std::map<std::string, std::vector<Span>> of_;
  std::set<std::string> known_;
};

bool is_outdated(const TestFacts& t, const analysis::UnitGraph& now, const fs::path& root) { return !t.passed || !is_current(t, now, root); }

// Lines as pairs [first, last].
json to_json(const std::vector<int>& lines) {
  json out = json::array();
  for (std::size_t i = 0; i < lines.size(); ++i) {
    auto k = i;
    while (k + 1 < lines.size() && lines[k + 1] == lines[k] + 1) ++k;
    out.push_back({lines[i], lines[k]});
    i = k;
  }
  return out;
}
std::vector<int> lines_from(const json& j) {
  std::vector<int> out;
  for (const auto& r : j) {
    if (!r.is_array() || r.size() != 2 || !r[0].is_number_integer() || !r[1].is_number_integer()) continue;
    for (int n = r[0]; n <= r[1].get<int>(); ++n) out.push_back(n);
  }
  return out;
}

std::string part_of(const guarantees::Assembly& a, const Covered& c) {
  const auto u = a.graph->find(c.block, c.unit);
  return u ? a.parts[a.of_unit[*u]].id() : std::string();
}

}  // namespace

const TestFacts* TestMap::find(std::string_view name) const {
  const auto it = std::ranges::find(tests, name, &TestFacts::name);
  return it == tests.end() ? nullptr : &*it;
}

Result<TestMap> measure_tests(IRig& rig, const analysis::UnitGraph& graph, const MeasureOptions& o) {
  const auto start = std::chrono::steady_clock::now();
  const auto built = rig.build();
  if (!built) return std::unexpected(built.error());
  if (!built->ok) return fail("evidence.build", "the project does not build, no test was run\n" + built->summary);
  const auto names = rig.tests();
  if (!names) return std::unexpected(names.error());

  std::vector<std::optional<TestFacts>> found(names->size());
  std::vector<std::size_t> open;
  for (std::size_t i = 0; i < names->size(); ++i) {
    const auto* old = o.before == nullptr ? nullptr : o.before->find((*names)[i]);
    if (old != nullptr && !is_outdated(*old, graph, rig.tree())) found[i] = *old;
    else open.push_back(i);
  }
  const std::function<TestMap()> so_far = [&] {
    TestMap m;
    for (const auto& f : found) {
      if (f) m.tests.push_back(*f);
    }
    return m;
  };

  const Lines lines(graph);
  std::vector<std::vector<std::string>> scripts;
  for (const auto i : open) scripts.push_back(rig.files_of((*names)[i]));
  std::mutex mu;
  std::size_t next = 0, done = 0;
  std::optional<Error> wrong;
  auto work = [&] {
    for (;;) {
      std::size_t at = 0;
      {
        const std::lock_guard hold(mu);
        const bool late = o.budget.count() > 0 && std::chrono::steady_clock::now() - start > o.budget;
        if (next == open.size() || wrong || late || base::cancel_requested()) return;
        at = next++;
      }
      const auto i = open[at];
      const auto ran = rig.run((*names)[i], true);
      auto facts = ran ? std::optional(lines.facts((*names)[i], *ran, scripts[at], rig.tree())) : std::nullopt;
      if (const auto* old = facts && o.before != nullptr ? o.before->find((*names)[i]) : nullptr) facts->asked = old->asked;
      const std::lock_guard hold(mu);
      if (!ran) {
        if (!wrong) wrong = ran.error();
        return;
      }
      found[i] = std::move(facts);
      ++done;
      if (o.on_progress) o.on_progress(done, open.size(), so_far);
    }
  };
  {
    std::vector<std::jthread> others;
    for (int i = 1; i < std::min<int>(o.jobs, static_cast<int>(open.size())); ++i) others.emplace_back(work);
    work();
  }
  if (wrong) return std::unexpected(*wrong);
  return so_far();
}

std::string home_of(const project::Schema& schema, const TestFacts& test, int lines) {
  std::map<std::string, int> count;
  for (const auto& c : test.units) count[c.block] += c.lines;
  std::vector<std::string> run, shared;
  for (const auto& [block, n] : count) {
    if (n < lines) continue;
    const auto* b = schema.find(block);
    (b != nullptr && b->kind == project::BlockKind::Shared ? shared : run).push_back(block);
  }
  if (run.empty()) run = std::move(shared);
  if (run.empty()) return {};
  auto holds_all = [&](const std::string& id) { return std::ranges::all_of(run, [&](const std::string& b) { return b == id || schema.is_under(id, b); }); };
  if (holds_all(run[0])) return run[0];
  for (const auto& up : schema.ancestors(run[0])) {  // the nearest first
    if (holds_all(up)) return up;
  }
  return {};
}

bool is_current(const TestFacts& test, const analysis::UnitGraph& now, const fs::path& root) {
  for (const auto& c : test.units) {
    const auto u = now.find(c.block, c.unit);
    if (!u || now.units[*u].hash != c.hash) return false;
  }
  return std::ranges::none_of(test.files, [&](const TestFile& f) { return hash_of(root / f.path) != f.hash; });
}

std::vector<std::string> outdated(const TestMap& map, const analysis::UnitGraph& now, const fs::path& root) {
  std::vector<std::string> out;
  for (const auto& t : map.tests) {
    if (is_outdated(t, now, root)) out.push_back(t.name);
  }
  return out;
}

std::vector<Suspect> suspects(const TestMap& map, const guarantees::Assembly& now) {
  struct Count {
    int failed = 0, passed = 0;
  };
  std::map<std::string, Count> parts;
  std::map<std::string, std::map<std::string, Count>> units;
  int failing = 0;
  for (const auto& t : map.tests) {
    failing += t.passed ? 0 : 1;
    std::set<std::string> here;
    for (const auto& c : t.units) {
      const auto part = part_of(now, c);
      if (part.empty()) continue;
      here.insert(part);
      auto& u = units[part][c.unit];
      ++(t.passed ? u.passed : u.failed);
    }
    for (const auto& p : here) ++(t.passed ? parts[p].passed : parts[p].failed);
  }
  auto score = [&](const Count& c) { return c.failed == 0 ? 0.0 : c.failed / std::sqrt(static_cast<double>(failing) * (c.failed + c.passed)); };
  std::vector<Suspect> out;
  for (const auto& [part, c] : parts) {
    if (c.failed == 0) continue;
    Suspect s{part, score(c), c.failed, c.passed, {}};
    double best = 0;
    for (const auto& [_, u] : units[part]) best = std::max(best, score(u));
    for (const auto& [name, u] : units[part]) {
      if (score(u) >= best - 1e-9) s.units.push_back(name);
    }
    out.push_back(std::move(s));
  }
  std::ranges::stable_sort(out, std::greater{}, &Suspect::score);
  return out;
}

fs::path tests_file(const fs::path& root) { return root / ".karkas" / "cache" / "evidence" / "tests.json"; }

Result<TestMap> load_tests(const fs::path& file) {
  TestMap m;
  std::error_code ec;
  if (!fs::exists(file, ec)) return m;
  const auto text = base::read_file(file);
  if (!text) return std::unexpected(text.error());
  const auto j = json::parse(*text, nullptr, false);
  if (!j.is_object() || !j.contains("tests") || !j["tests"].is_array()) return fail("evidence", file.string() + " is no map of the tests: delete it, `karkas spec tests` makes it again");
  const auto list = [](const json& x, const char* key) {
    const auto it = x.find(key);
    return it != x.end() && it->is_array() ? *it : json::array();
  };
  for (const auto& x : j["tests"]) {
    if (!x.is_object()) continue;
    TestFacts t;
    t.name = base::json_text(x, "name");
    t.passed = x.contains("passed") && x["passed"] == true;
    for (const auto& u : list(x, "units")) {
      if (u.is_array() && u.size() == 4 && u[0].is_string() && u[1].is_string() && u[2].is_number_integer() && u[3].is_string()) t.units.push_back({u[0], u[1], u[2], u[3]});
    }
    for (const auto& f : list(x, "files")) {
      if (f.is_array() && f.size() == 3 && f[0].is_string() && f[1].is_string()) t.files.push_back({f[0], f[1], lines_from(f[2])});
    }
    t.asked = base::json_text(x, "asked");
    if (!t.name.empty()) m.tests.push_back(std::move(t));
  }
  return m;
}

Result<void> save_tests(const fs::path& file, const TestMap& map) {
  json tests = json::array();
  for (const auto& t : map.tests) {
    json units = json::array(), files = json::array();
    for (const auto& c : t.units) units.push_back({c.block, c.unit, c.lines, c.hash});
    for (const auto& f : t.files) files.push_back({f.path, f.hash, to_json(f.lines)});
    json one = {{"name", t.name}, {"passed", t.passed}, {"units", std::move(units)}, {"files", std::move(files)}};
    if (!t.asked.empty()) one["asked"] = t.asked;
    tests.push_back(std::move(one));
  }
  return base::write_file(file, base::dump_json({{"schema", "karkas.tests/1"}, {"tests", std::move(tests)}}) + "\n");
}

std::string to_text(const TestMap& map, const guarantees::Assembly& now, int home_lines) {
  std::map<std::string, int> homes;
  std::vector<std::string> failing;
  std::set<std::string> run;
  for (const auto& t : map.tests) {
    const auto home = home_of(*now.schema, t, home_lines);
    ++homes[home.empty() ? (t.units.empty() ? "nothing of the blocks" : "the project") : home];
    if (!t.passed) failing.push_back(t.name);
    for (const auto& c : t.units) run.insert(part_of(now, c));
  }
  auto out = fmt::format("{} tests, {} fail\n", map.tests.size(), failing.size());
  std::vector<std::pair<std::string, int>> order(homes.begin(), homes.end());
  std::ranges::stable_sort(order, std::greater{}, &std::pair<std::string, int>::second);
  std::vector<std::string> lines;
  for (const auto& [home, n] : order) lines.push_back(fmt::format("{} {}", home, n));
  if (!lines.empty()) out += "they belong to: " + base::join(lines, ", ") + "\n";
  // A block none of whose parts is run stands for them.
  std::vector<std::string> none;
  std::map<std::string, std::pair<std::vector<std::string>, bool>> not_run;  // block → its parts no test runs, is another one run
  for (const auto& p : now.parts) {
    if (std::ranges::none_of(p.units, [&](std::size_t u) { return now.graph->units[u].kind == "function"; })) continue;
    auto& [parts, any] = not_run[p.block];
    if (run.contains(p.id())) any = true;
    else parts.push_back(p.id());
  }
  for (const auto& [block, x] : not_run) {
    if (x.first.empty()) continue;
    if (x.second) none.insert(none.end(), x.first.begin(), x.first.end());
    else none.push_back(block);
  }
  if (!none.empty()) out += "no test runs: " + base::join(none, ", ") + "\n";
  int gives = 0, proved = 0, trusted = 0;
  for (const auto& p : now.parts) {
    for (const auto* g : p.gives) {
      if (g->inner) continue;
      ++gives;
      proved += std::ranges::any_of(p.card->proofs, [&](const project::Proof& x) { return x.part == p.name && x.id == g->id; }) ? 1 : 0;
      trusted += g->trust == "test" ? 1 : 0;
    }
  }
  if (gives > 0) out += fmt::format("{} guarantees: {} with a test, {} trusted by it\n", gives, proved, trusted);
  for (const auto& f : failing) out += "fails: " + f + "\n";
  return out;
}

std::string to_text(const std::vector<Suspect>& all, std::size_t most) {
  if (all.empty()) return "no test that was measured fails\n";
  std::string out = "parts the failing tests run, by how seldom the passing ones do (Ochiai)\n";
  for (std::size_t i = 0; i < std::min(most, all.size()); ++i) {
    const auto& s = all[i];
    auto units = s.units;
    if (units.size() > 5) {
      units.resize(5);
      units.emplace_back("...");
    }
    out += fmt::format("{:.2f}  {}  {} failing, {} passing: {}\n", s.score, s.part, s.failed, s.passed, base::join(units, ", "));
  }
  if (all.size() > most) out += fmt::format("... {} more\n", all.size() - most);
  return out;
}

}  // namespace kk::build
