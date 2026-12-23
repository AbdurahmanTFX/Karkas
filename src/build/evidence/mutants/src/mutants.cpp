#include "kk/build/mutants.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/units.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/hash.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/rig.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

// How long a test may take with a change: so much longer than without it.
constexpr int kTimes = 5;
constexpr std::chrono::seconds kLeast{5};

// A changed file of the copy gets its text back, whatever happens.
class Restored {
 public:
  Restored(fs::path file, std::string text) : file_(std::move(file)), text_(std::move(text)) {}
  ~Restored() { (void)back(); }
  Restored(const Restored&) = delete;
  Restored& operator=(const Restored&) = delete;
  [[nodiscard]] const std::string& text() const { return text_; }
  VoidResult back() {
    if (!changed_) return {};
    changed_ = false;
    return base::write_file(file_, text_);
  }
  VoidResult put(const std::string& text) {
    changed_ = true;
    return base::write_file(file_, text);
  }

 private:
  fs::path file_;
  std::string text_;
  bool changed_ = false;
};

using Limits = std::map<std::string, std::chrono::seconds>;

// One small wrong change in the copy, built when somebody has to know, and what the tests say of it.
class Trial {
 public:
  Trial(IRig& rig, const Mutant& m, Seen::Change& known, const std::vector<std::string>& tests, const Limits& limits)
      : rig_(rig), m_(m), known_(known), tests_(tests), limits_(limits) {}

  Result<bool> builds() {
    if (known_.builds && (kept_ || !*known_.builds)) return *known_.builds;
    const auto file = rig_.tree() / m_.file;
    if (!base::is_within(rig_.tree(), file.parent_path())) return fail("evidence", fmt::format("{} lies outside of the copy, a link leads there: it is not changed", m_.file));
    auto text = base::read_file(file);
    if (!text) return std::unexpected(text.error());
    kept_.emplace(file, std::move(*text));
    if (auto w = kept_->put(mutated(kept_->text(), m_.change)); !w) return std::unexpected(w.error());
    const auto b = rig_.build(tests_);
    if (!b) return std::unexpected(b.error());
    known_.builds = b->ok;
    return b->ok;
  }

  // Does one of these fail now?
  Result<bool> noticed(const std::vector<std::string>& tests) {
    if (std::ranges::any_of(tests, [&](const auto& t) { return known_.passed.contains(t) && !known_.passed.at(t); })) return true;
    for (const auto& t : tests) {
      const auto x = ask(t);
      if (!x) return std::unexpected(x.error());
      if (*x != Said::Passed) return true;
    }
    return false;
  }

  // All of them, for whoever asks next; not after one that ran without end: the others may do the same.
  VoidResult ask_all(const std::vector<std::string>& tests) {
    for (const auto& t : tests) {
      const auto x = ask(t);
      if (!x) return std::unexpected(x.error());
      if (*x == Said::Nothing) break;
    }
    return {};
  }

 private:
  enum class Said { Passed, Failed, Nothing };  // Nothing: it ran without end

  Result<Said> ask(const std::string& t) {
    if (const auto it = known_.passed.find(t); it != known_.passed.end()) return it->second ? Said::Passed : Said::Failed;
    if (const auto b = builds(); !b) return std::unexpected(b.error());
    const auto x = rig_.run(t, false, limits_.at(t));
    if (!x) return std::unexpected(x.error());
    known_.passed[t] = x->passed;
    return x->passed ? Said::Passed : x->timed_out ? Said::Nothing : Said::Failed;
  }

  IRig& rig_;
  const Mutant& m_;
  Seen::Change& known_;
  const std::vector<std::string>& tests_;
  const Limits& limits_;
  std::optional<Restored> kept_;
};

}  // namespace

std::vector<Mutant> choose_mutants(std::vector<Mutant> all, int most, std::string_view seed) {
  std::map<std::string, std::vector<std::pair<std::string, Mutant>>> kinds;
  for (auto& m : all) {
    auto key = base::xxh3_hex(fmt::format("{}|{}|{}|{}|{}", seed, m.file, m.change.from, m.change.to, m.change.text));
    kinds[m.change.kind].emplace_back(std::move(key), std::move(m));
  }
  for (auto& [_, of] : kinds) std::ranges::sort(of, {}, &std::pair<std::string, Mutant>::first);
  std::vector<Mutant> out;
  for (std::size_t i = 0; std::ssize(out) < most; ++i) {
    bool any = false;
    for (auto& [_, of] : kinds) {
      if (i >= of.size() || std::ssize(out) >= most) continue;
      out.push_back(std::move(of[i].second));
      any = true;
    }
    if (!any) break;
  }
  return out;
}

Result<GuaranteeCheck> check_guarantee(IRig& rig, const guarantees::Assembly& a, std::string_view ref, const CheckOptions& o) {
  const auto r = project::parse_claim_ref(ref);
  const auto part = r ? a.find(r->block + ":" + r->part) : std::nullopt;
  const project::Give* give = nullptr;
  if (part) {
    for (const auto* g : a.parts[*part].gives) {
      if (g->id == r->id) give = g;
    }
  }
  if (give == nullptr) return fail("spec.guarantee", fmt::format("there is no guarantee '{}'", ref));
  GuaranteeCheck out;
  out.ref = std::string(ref);
  for (const auto& p : a.parts[*part].card->proofs) {
    if (p.part == r->part && p.id == r->id) out.tests.push_back(p.test);
  }
  if (out.tests.empty()) return fail("spec.guarantee", fmt::format("no test is linked to {}", ref));

  auto all_tests = out.tests;
  for (const auto& t : o.others) {
    if (std::ranges::find(all_tests, t) == all_tests.end()) all_tests.push_back(t);
  }
  const auto built = rig.build(all_tests);
  if (!built) return std::unexpected(built.error());
  if (!built->ok) return fail("evidence.build", "the project does not build\n" + built->summary);
  std::map<std::string, std::set<int>> ran;
  Limits limit;  // a change may make a test run without end
  std::vector<std::string> others;
  for (std::size_t i = 0; i < all_tests.size(); ++i) {
    const auto& t = all_tests[i];
    const bool own = i < out.tests.size();
    const auto start = std::chrono::steady_clock::now();
    const auto x = rig.run(t, own);
    limit[t] = kLeast + std::chrono::ceil<std::chrono::seconds>(kTimes * (std::chrono::steady_clock::now() - start));
    if (!x) return std::unexpected(x.error());
    if (!own) {
      if (x->passed) others.push_back(t);  // one that fails already would notice everything
      continue;
    }
    if (!x->passed) return fail("evidence.test", fmt::format("the test '{}' of {} fails without any change of the code\n{}", t, ref, why_failed(*x, rig.tree())));
    for (const auto& [file, lines] : x->lines) ran[file].insert(lines.begin(), lines.end());
  }

  auto units = guarantees::evidence_of(a, *part, *give).units;
  if (units.empty()) units = a.parts[*part].units;
  std::map<std::string, std::set<int>> lines;
  for (const auto u : units) {
    for (const auto& at : a.graph->units[u].at) {
      if (at.prototype || !ran.contains(at.path)) continue;
      for (const int line : ran.at(at.path)) {
        if (line >= at.from && line <= at.to) lines[at.path].insert(line);
      }
    }
  }
  std::vector<Mutant> all;
  for (const auto& [file, of] : lines) {
    const auto* lang = project::language_of(file);
    const auto text = base::read_file(rig.tree() / file);
    if (lang == nullptr || !text) continue;
    for (auto& m : mutations_of(*lang, *text, {of.begin(), of.end()})) all.push_back({file, std::move(m)});
  }

  const auto count = static_cast<int>(all.size());
  int tried = 0;
  Seen here;
  auto& seen = o.seen != nullptr ? *o.seen : here;
  auto useful = out.tests;
  useful.insert(useful.end(), others.begin(), others.end());
  for (auto& m : choose_mutants(std::move(all), count, r->block)) {  // the same few for every guarantee of the block
    if (out.killed + out.alive >= o.most || tried++ >= 2 * o.most) break;
    if (base::cancel_requested()) return fail("cancelled", "stopped by the user");
    if (o.on_mutant) o.on_mutant(fmt::format("{}:{} {}", m.file, m.change.line, m.change.shown));
    auto& known = seen.changes[fmt::format("{}|{}|{}|{}", m.file, m.change.from, m.change.to, m.change.text)];
    Trial trial(rig, m, known, all_tests, limit);
    if (!known.builds) {
      if (const auto b = trial.builds(); !b) return std::unexpected(b.error());
      if (o.seen != nullptr && *known.builds && rig.compiles()) {  // the build is dear, the tests are not
        if (const auto asked = trial.ask_all(useful); !asked) return std::unexpected(asked.error());
      }
    }
    if (!*known.builds) {
      ++out.broken;
      continue;
    }
    const auto own = trial.noticed(out.tests);
    if (!own) return std::unexpected(own.error());
    if (*own) {
      ++out.killed;
      continue;
    }
    ++out.alive;
    const auto other = trial.noticed(others);
    if (!other) return std::unexpected(other.error());
    (*other ? out.elsewhere : out.survivors).push_back(std::move(m));
  }
  return out;
}

std::string to_text(const GuaranteeCheck& c) {
  if (c.killed + c.alive == 0) return fmt::format("{}  its code offers nothing small to change, so nothing is said of its tests\n", c.ref);
  auto out = fmt::format("{}  its tests notice {} of {} small wrong changes ({:.0f}%)", c.ref, c.killed, c.killed + c.alive, 100 * c.kill_rate());
  if (!c.elsewhere.empty()) out += fmt::format(", other tests {} more", c.elsewhere.size());
  if (c.broken > 0) out += fmt::format(", {} did not build", c.broken);
  out += "\n";
  for (const auto& m : c.survivors) out += fmt::format("  not noticed: {}:{}  {}\n", m.file, m.change.line, m.change.shown);
  return out;
}

}  // namespace kk::build
