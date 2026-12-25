// karkas spec tests, suspects, mutants, shrink (docs/adr/0095): what the tests of the project say about its code. They are built
// and run in a copy under .karkas/cache/evidence; no model is asked.
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "app.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/build/mutants.hpp"
#include "kk/build/rig.hpp"
#include "kk/build/shrink.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/config.hpp"
#include "spec.hpp"

namespace kk::cli {

namespace {

using Clock = std::chrono::steady_clock;

template <class T>
T or_die(Result<T> r) {
  if (!r) die(r.error().message, r.error().code == "cancelled" ? 130 : 1);
  return std::move(*r);
}

std::unique_ptr<build::IRig> rig_of(const fs::path& root, const project::Config& cfg) {
  std::cerr << "· the project is built with counters in a copy of its own, .karkas/cache/evidence (the first time all of it)\n";
  return or_die(build::make_rig(root, cfg));
}

void tests_of(CLI::App& spec, App& app) {
  static bool all = false, due = false;
  static int jobs = 1, minutes = 0;
  auto* cmd = spec.add_subcommand("tests", "runs each test alone and keeps which functions it runs: the block it belongs to, the tests a change asks for");
  cmd->add_flag("--all", all, "every test again, not only the new ones, those that failed and those whose code changed");
  cmd->add_flag("--due", due, "runs nothing: names the tests that failed or whose code changed since, one a line");
  cmd->add_option("--jobs", jobs, "so many at a time (default 1); more only where the tests do not disturb each other");
  cmd->add_option("--minutes", minutes, "starts no test after so many minutes; the next call goes on from there");
  cmd->callback([&app] {
    const auto root = app.root();
    const auto cfg = or_die(project::load_config(root));
    const auto file = build::tests_file(root);
    const auto before = or_die(build::load_tests(file));
    const auto idx = open_index(root);
    const auto book = open_book(*idx);
    const auto& a = book->assembly();
    if (due) {
      for (const auto& t : build::outdated(before, *a.graph, root)) std::cout << t << "\n";
      return;
    }
    stop_gently();
    const auto rig = rig_of(root, cfg);
    build::MeasureOptions o;
    if (!all) o.before = &before;
    o.jobs = std::max(1, jobs);
    o.budget = std::chrono::minutes(std::max(0, minutes));
    auto told = Clock::now();
    o.on_progress = [&](std::size_t done, std::size_t of, const std::function<build::TestMap()>& so_far) {
      if (done == of || Clock::now() - told < std::chrono::seconds(20)) return;
      told = Clock::now();
      std::cerr << fmt::format("· {} of {} tests\n", done, of);
      (void)build::save_tests(file, so_far());  // a run that is cut off is not lost
    };
    const auto map = or_die(build::measure_tests(*rig, *a.graph, o));
    if (auto s = build::save_tests(file, map); !s) die(s.error().message);
    const auto marks = or_die(open_marks(*idx));
    std::string linked;
    for (const auto& p : build::proofs_by_name(map, marks->assembly())) {
      const auto r = *project::parse_claim_ref(p.ref);
      const auto& there = marks->schema().find(r.block)->proofs;
      if (std::ranges::any_of(there, [&](const project::Proof& x) { return x.part == r.part && x.id == r.id && x.test == p.test; })) continue;
      if (auto w = marks->add_proof(p.ref, p.test); !w) die(w.error().str());
      linked += fmt::format("  {}  <- \"{}\"\n", p.ref, p.test);
    }
    std::cout << build::to_text(map, marks->assembly(), cfg.evidence.home_lines) << build::to_text(build::hidden_links(map, marks->assembly(), app.root(), cfg.evidence.home_lines));
    if (!linked.empty()) std::cout << "linked by the names of the tests:\n" << linked;
    if (const auto v = build::vouched_for(map, marks->assembly(), root); !v.empty())
      std::cout << "their code changed and their tests still pass: " << base::join(v, ", ") << " (karkas spec holds --tested confirms them)\n";
    const auto there = or_die(rig->tests());
    if (const auto lost = build::lost_proofs(there, marks->assembly()); !lost.empty()) {
      std::cout << "no test has the name these cards give (renamed, removed?):\n";
      for (const auto& p : lost) std::cout << fmt::format("  {}  <- \"{}\"\n", p.ref, p.test);
    }
    if (const auto left = there.size() - map.tests.size(); left > 0) std::cout << left << " tests are left: the same command goes on\n";
  });
}

void suspects_of(CLI::App& spec, App& app) {
  static std::size_t top = 10;
  auto* cmd = spec.add_subcommand("suspects", "the parts the failing tests run and the passing ones do not, by the last karkas spec tests");
  cmd->add_option("--top", top, "rows");
  cmd->callback([&app] {
    const auto root = app.root();
    const auto map = or_die(build::load_tests(build::tests_file(root)));
    if (map.tests.empty()) die("no test was measured yet: karkas spec tests");
    const auto idx = open_index(root);
    const auto book = open_book(*idx);
    std::cout << build::to_text(build::suspects(map, book->assembly()), top);
  });
}

// The guarantees of a guarantee, a part, a block, a group or the project ("") that a test is linked to.
std::vector<std::string> with_a_test(const guarantees::Assembly& a, const std::string& what) {
  std::vector<std::string> out;
  for (const auto& p : a.parts) {
    for (const auto* g : p.gives) {
      const auto ref = fmt::format("{}.G{}", p.id(), g->id);
      if (!what.empty() && what != ref && what != p.id() && what != p.block && !a.schema->is_under(what, p.block)) continue;
      if (std::ranges::any_of(p.card->proofs, [&](const project::Proof& x) { return x.part == p.name && x.id == g->id; })) out.push_back(ref);
    }
  }
  return out;
}

void mutants_of(CLI::App& spec, App& app) {
  static std::string what;
  static int most = 0;
  auto* cmd = spec.add_subcommand("mutants", "changes the code a guarantee speaks of in small wrong ways, one at a time: do its tests notice? It is trusted by them when they notice half, or some while all tests of the block notice four of five");
  cmd->add_option("what", what, "a guarantee (block:part.G1), a part, a block or a group; none: every guarantee a test is linked to");
  cmd->add_option("--most", most, "changes a guarantee (default: [evidence] mutants)");
  cmd->callback([&app] {
    const auto root = app.root();
    const auto cfg = or_die(project::load_config(root));
    const auto idx = open_index(root);
    const auto marks = or_die(open_marks(*idx));
    const auto refs = with_a_test(marks->assembly(), what);
    if (refs.empty()) die("no test is linked to a guarantee" + (what.empty() ? std::string() : " of " + what) + ": a line `proof <part>.G1 \"<test>\"` on the card links one");
    stop_gently();
    const auto rig = rig_of(root, cfg);
    build::Seen seen;
    for (const auto& ref : refs) {
      build::CheckOptions o{.most = most > 0 ? most : cfg.evidence.mutants, .seen = &seen, .on_mutant = [](std::string_view m) { std::cerr << "· " << m << "\n"; }};
      if (const auto* b = marks->schema().find(ref.substr(0, ref.find(':')))) {  // a change they notice breaks another promise of the block
        for (const auto& p : b->proofs) o.others.push_back(p.test);
      }
      const auto r = build::check_guarantee(*rig, marks->assembly(), ref, o);
      if (!r && r.error().code == "cancelled") die(r.error().message, 130);
      std::cout << (r ? build::to_text(*r) : ref + ": " + r.error().message + "\n");
      if (!r || r->killed + r->alive == 0) continue;
      if (auto w = marks->set_kill(ref, r->kill_rate(), r->noticed()); !w) die(w.error().str());
    }
  });
}

void shrink_of(CLI::App& spec, App& app) {
  static std::string test, base;
  auto* cmd = spec.add_subcommand("shrink", "the smallest part of a change that makes a test fail: pieces of the diff are left out as long as it still fails");
  cmd->add_option("--test", test, "its name, as ctest or karkas spec tests says it")->required();
  cmd->add_option("--base", base, "a revision where it passed; the change goes from there to the files as they are now")->required();
  cmd->callback([&app] {
    const auto root = app.root();
    const auto cfg = or_die(project::load_config(root));
    const auto change = or_die(build::change_since(root, base));
    const auto idx = open_index(root);
    const auto book = open_book(*idx);
    stop_gently();
    const auto rig = rig_of(root, cfg);
    const auto found = or_die(build::smallest_failing_change(*rig, book->assembly(), change, test, [](int runs, std::size_t left) { std::cerr << fmt::format("· build {}: {} pieces of the change\n", runs, left); }));
    std::cout << build::to_text(found);
    if (!found.problem.empty()) std::exit(1);
  });
}

}  // namespace

void confirm_tested(App& app) {
  const auto root = app.root();
  const auto map = or_die(build::load_tests(build::tests_file(root)));
  if (map.tests.empty()) die("no test was measured yet: karkas spec tests");
  const auto idx = open_index(root);
  const auto marks = or_die(open_marks(*idx));
  const auto refs = build::vouched_for(map, marks->assembly(), root);
  for (const auto& ref : refs) {
    const auto r = *project::parse_claim_ref(ref);
    const auto done = or_die(marks->still_holds(r.block + ":" + r.part, {fmt::format("G{}", r.id)}, edit::Says::Test));
    if (!done.problems.empty()) die(base::join(done.problems, "\n"));
    std::cout << ref << " holds, by its tests\n";
  }
  std::cout << (refs.empty() ? "no guarantee that is behind its code is vouched for by its tests\n"
                             : "something new in this code has no guarantee yet: karkas spec mark <part> --again asks a model about it. karkas spec mutants measures the tests on the new code\n");
}

void add_evidence(CLI::App& spec, App& app) {
  tests_of(spec, app);
  suspects_of(spec, app);
  mutants_of(spec, app);
  shrink_of(spec, app);
}

}  // namespace kk::cli
