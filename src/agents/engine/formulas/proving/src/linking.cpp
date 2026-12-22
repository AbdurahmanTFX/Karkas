// A model says which guarantees a test checks; the program looks at the lines it names.
#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "checks.hpp"
#include "kk/agents/answer_tools.hpp"
#include "kk/agents/asking.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/proving.hpp"
#include "kk/agents/proving_options.hpp"
#include "kk/base/error.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

using edit::Marks;
using json = nlohmann::json;

namespace {

constexpr std::int64_t kAnswer = 150;       // tokens of an answer, for the estimate
constexpr std::size_t kMostClaims = 40;     // guarantees shown for one test, those it runs most of first
constexpr std::size_t kMostBlocks = 12;     // names of other blocks it runs

class Linking {
 public:
  Linking(Desk& desk, const ProvingOptions& o) : desk_(desk), o_(o), asker_(desk, {}, o.budget_usd) {}

  struct Job {
    std::string test, block, text, seen;  // seen: the hash of what the model gets
    std::vector<std::string> claims;
    std::vector<build::TestCode> code;
  };

  VoidResult open(Marks::Disk disk) {
    if (!o_.what.empty()) {
      const auto schema = desk_.schema();
      if (!schema) return std::unexpected(schema.error());
      if (schema->find(o_.what) == nullptr) return fail("not_found", fmt::format("there is no block '{}'", o_.what));
    }
    auto map = build::load_tests(build::tests_file(desk_.root));
    if (!map) return std::unexpected(map.error());
    if (map->tests.empty()) return fail("evidence", "no test was measured yet: karkas spec tests says which test runs what");
    map_ = std::move(*map);
    auto m = open_marks(desk_, disk);
    if (!m) return std::unexpected(m.error());
    marks_ = std::move(*m);
    choose();
    return {};
  }

  [[nodiscard]] const std::vector<Job>& jobs() const { return jobs_; }
  [[nodiscard]] std::string system() { return desk_.prompt("linker", {{"predicates", guarantees::predicates_text(marks_->schema().words)}}); }
  [[nodiscard]] static Question question(const Job& j) { return {.role = "linker", .block = j.block}; }

  Result<Linked> run() {
    system_ = system();
    side_by_side(desk_, jobs_.size(), [&](std::size_t i) { one(jobs_[i]); });
    if (auto s = build::save_tests(build::tests_file(desk_.root), map_); !s) return std::unexpected(s.error());
    desk_.reindex();
    if (asker_.stopped() && asked_ == 0) return fail("cancelled", "stopped by the user");
    std::ranges::stable_sort(proofs_, {}, &Linked::Proof::ref);
    Linked out{text(), std::move(proofs_), asker_.tokens(), asker_.cost()};
    return out;
  }

  // What was not asked about, and why.
  [[nodiscard]] std::string left_out() const {
    std::string out;
    auto say = [&](int n, const char* why) {
      if (n > 0) out += fmt::format("{} {}\n", n, why);
    };
    say(more_, "tests more than were asked for: the same command goes on");
    say(late_, "tests failed or ran other code than there is now: karkas spec tests");
    say(none_, "tests run no code with a guarantee: karkas spec mark writes guarantees");
    say(long_, "tests are longer than [spec] slice_tokens");
    say(seen_, "tests were asked about before and nothing changed since");
    return out;
  }

 private:
  void choose() {
    const auto& a = marks_->assembly();
    const auto old = build::outdated(map_, *a.graph, desk_.root);
    const std::set<std::string> late(old.begin(), old.end());
    for (const auto& t : map_.tests) {
      const auto home = build::home_of(*a.schema, t, desk_.cfg.evidence.home_lines);
      if (!o_.what.empty() && home != o_.what && !a.schema->is_under(o_.what, home)) continue;
      if (late.contains(t.name)) {
        ++late_;
        continue;
      }
      auto j = job(a, t, home);
      if (j.claims.empty() || j.code.empty()) {
        ++none_;
      } else if (static_cast<int>(base::estimate_tokens(j.text)) > desk_.cfg.spec.slice_tokens) {
        ++long_;
      } else if (!o_.again && t.asked == j.seen) {
        ++seen_;
      } else {
        jobs_.push_back(std::move(j));
      }
    }
    if (o_.tests > 0 && jobs_.size() > static_cast<std::size_t>(o_.tests)) {
      more_ = static_cast<int>(jobs_.size()) - o_.tests;
      jobs_.resize(static_cast<std::size_t>(o_.tests));
    }
  }

  // Where a test of several blocks enters: parts it runs that no other part it runs uses, and those the outside of its home sees.
  static std::vector<std::size_t> entries(const guarantees::Assembly& a, const build::TestFacts& t, const std::string& home) {
    std::set<std::size_t> ran;
    for (const auto& c : t.units) {
      if (const auto u = a.graph->find(c.block, c.unit)) ran.insert(a.of_unit[*u]);
    }
    std::set<std::size_t> out;
    for (const auto p : ran) {
      if (std::ranges::none_of(a.parts[p].used_by, [&](std::size_t q) { return ran.contains(q); })) out.insert(p);
    }
    for (const auto p : a.visible(home)) {
      if (ran.contains(p)) out.insert(p);
    }
    return {out.begin(), out.end()};
  }

  // The guarantees whose evidence the test runs: of the parts of its block, of a test of several blocks where it enters.
  static Job job(const guarantees::Assembly& a, const build::TestFacts& t, const std::string& home) {
    struct Candidate {
      std::string ref;
      const project::Give* give;
      std::vector<std::string> functions;
      int lines = 0;
    };
    const auto* b = a.schema->find(home);
    const bool one = b != nullptr && b->has_code();
    std::vector<std::size_t> parts;
    if (one) {
      const auto [first, last] = a.of(home);
      for (auto p = first; p < last; ++p) parts.push_back(p);
    } else {
      parts = entries(a, t, home);
    }
    std::vector<Candidate> all;
    for (const auto p : parts) {
      for (const auto* g : a.parts[p].gives) {
        if (g->inner) continue;
        Candidate c{fmt::format("{}.G{}", a.parts[p].id(), g->id), g, {}};
        for (const auto u : guarantees::evidence_of(a, p, *g).units) {
          const auto& unit = a.graph->units[u];
          const auto ran = std::ranges::find_if(t.units, [&](const build::Covered& x) { return x.block == unit.block && x.unit == unit.name; });
          if (ran == t.units.end()) continue;
          c.functions.push_back(unit.name);
          c.lines += ran->lines;
        }
        if (!c.functions.empty()) all.push_back(std::move(c));
      }
    }
    if (all.size() > kMostClaims) {
      std::ranges::stable_sort(all, std::greater{}, &Candidate::lines);
      all.resize(kMostClaims);
    }
    Job j;
    j.test = t.name;
    j.block = one ? home : "root";
    j.code = build::code_of(t, a.schema->root);
    j.text = "--- the test\n" + t.name + "\n";
    for (std::size_t i = 0; i < j.code.size(); ++i) {
      if (i == 0 || j.code[i].path != j.code[i - 1].path) j.text += "=== " + j.code[i].path + "\n";
      j.text += j.code[i].text;
    }
    j.text += "--- the guarantees of the code it runs\n";
    std::vector<const project::Claim*> claims;
    for (const auto& c : all) {
      j.claims.push_back(c.ref);
      claims.push_back(&c.give->claim);
      j.text += fmt::format("{} {}  in {}\n", c.ref, c.give->claim.str(), base::join(c.functions, ", "));
    }
    j.text += "--- what their words mean\n" + guarantees::words_of(a.schema->words, claims);
    std::set<std::string> others;
    for (const auto& u : t.units) {
      if (u.block != home) others.insert(u.block);
    }
    std::vector<std::string> names(others.begin(), others.end());
    if (names.size() > kMostBlocks) names.resize(kMostBlocks);
    if (!names.empty()) j.text += "--- other blocks it runs: " + base::join(names, ", ") + "\n";
    j.seen = base::xxh3_hex(j.text);
    return j;
  }

  void one(const Job& j) {
    {
      const std::lock_guard lk(mu_);
      if (auto why = asker_.spent(); !why.empty()) {
        left_.push_back(j.test);
        why_left_ = std::move(why);
        return;
      }
      ++asked_;
    }
    desk_.say("what does the test " + j.test + " check");
    std::vector<Link> links;
    const auto* facts = map_.find(j.test);
    AnswerToolHost host(links_tool(), [&](const json& answer) { return links_of(answer, j.claims, *facts, j.code, links); }, kAnswerRepeats);
    auto q = question(j);
    q.system = system_;
    q.text = j.text;
    const auto res = asker_.ask(q, host);
    const std::lock_guard lk(mu_);
    if (!host.taken()) {
      problems_.push_back(fmt::format("  {}: {}", j.test, no_answer(res, host)));
      return;
    }
    for (auto& t : map_.tests) {
      if (t.name == j.test) t.asked = j.seen;
    }
    if (links.empty()) ++nothing_;
    for (auto& l : links) {
      if (auto w = marks_->add_proof(l.claim, j.test); !w) problems_.push_back(fmt::format("  {}: {}", l.claim, w.error().message));
      else proofs_.push_back({l.claim, j.test, std::move(l.asserts)});
    }
  }

  [[nodiscard]] std::string text() const {
    std::string out;
    if (jobs_.empty()) out = "no test to ask about\n";
    else out = fmt::format("{} of {} tests: {} proofs, {} tests check none of the guarantees they run; {}\n", asked_, jobs_.size(), proofs_.size(), nothing_, asker_.bill());
    for (const auto& p : proofs_) out += fmt::format("  {}  <- \"{}\"  {}\n", p.ref, p.test, base::join(p.asserts, ", "));
    if (!problems_.empty()) out += "no answer that could be taken:\n" + base::join(problems_, "\n") + "\n";
    if (!left_.empty()) out += fmt::format("{} tests are left ({}): the same command goes on\n", left_.size(), why_left_);
    out += left_out();
    if (!proofs_.empty()) out += "karkas spec mutants says whether these tests notice wrong changes\n";
    return out;
  }

  Desk& desk_;
  ProvingOptions o_;
  Asker asker_;
  build::TestMap map_;
  std::unique_ptr<Marks> marks_;
  std::vector<Job> jobs_;
  std::string system_;
  int more_ = 0, late_ = 0, none_ = 0, long_ = 0, seen_ = 0;  // not asked about
  std::mutex mu_;                                  // the writer, the map and what follows
  int asked_ = 0, nothing_ = 0;
  std::vector<Linked::Proof> proofs_;
  std::vector<std::string> problems_, left_;
  std::string why_left_;
};

}  // namespace

Result<Linked> link_tests(Desk& desk, const ProvingOptions& o) {
  Linking l(desk, o);
  if (auto r = l.open(Marks::Disk::Write); !r) return std::unexpected(r.error());
  return l.run();
}

Result<std::string> link_estimate(Desk& desk, const ProvingOptions& o) {
  Linking l(desk, o);
  if (auto r = l.open(Marks::Disk::Hold); !r) return std::unexpected(r.error());
  if (l.jobs().empty()) return "no test to ask about\n" + l.left_out();
  Estimate all(desk);
  const auto system = static_cast<std::int64_t>(base::estimate_tokens(l.system()));
  std::string lines;
  for (const auto& j : l.jobs()) {
    const auto in = system + static_cast<std::int64_t>(base::estimate_tokens(j.text));
    all.add(tier_of(desk, Linking::question(j)), in, kAnswer);
    lines += fmt::format("  ~{:<6} {} guarantees  {}\n", in, j.claims.size(), j.test);
  }
  return fmt::format("{} tests, one answer each: {}\n", l.jobs().size(), all.str()) + lines + l.left_out();
}

}  // namespace kk::agents
