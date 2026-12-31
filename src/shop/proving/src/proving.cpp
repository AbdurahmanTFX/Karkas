#include "kk/shop/proving.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <iterator>
#include <memory>
#include <set>
#include <utility>

#include "kk/analysis/cmake.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/build/rig.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/taking.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

namespace {

// The program that shows how the node is used.
struct Example {
  std::map<std::string, std::string> files;
  std::string language;
};

Example example_of(const Node& n, std::string_view variant) {
  Example e{n.example(variant), language_of(variant)};
  if (e.files.empty()) e.files = n.example(e.language);  // code on a base is used as the language's own
  return e;
}

constexpr std::string_view kProgram = "example-program";  // the folder it is built into, in the copy of the rig

// In C++ it lies beside the blocks and is built with them; cmake/user.cmake is the place for what a person adds to the build.
VoidResult lay_example(const Catalogue& c, const Node& n, const Example& e, const fs::path& root) {
  std::vector<std::string> targets;
  for (const auto* x : with_taken(c, n)) {
    if (x->block) targets.push_back(analysis::cmake_target(x->id));
  }
  for (const auto& [name, text] : e.files) {
    if (auto r = base::write_file(root / "example" / name, text); !r) return r;
  }
  return base::write_file(root / "cmake" / "user.cmake",
                          fmt::format("file(GLOB_RECURSE kk_example example/*.cpp)\nadd_executable(kk_example ${{kk_example}})\ntarget_link_libraries(kk_example PRIVATE {})\n"
                                      "set_target_properties(kk_example PROPERTIES RUNTIME_OUTPUT_DIRECTORY \"${{CMAKE_CURRENT_SOURCE_DIR}}/{}$<0:>\")\n",
                                      base::join(targets, " "), kProgram));
}

// "" = it runs to its end and says that all is well.
Result<std::string> run_example(const Example& e, const fs::path& tree, const fs::path& block, std::chrono::seconds limit) {
  base::RunOptions o{.argv = {}, .cwd = tree, .timeout = limit};
  const auto at = block / "example";
  if (e.language == "cpp") {
    const auto program = tree / kProgram / "kk_example";
    o.argv = {fs::exists(program) ? program.string() : program.string() + ".exe"};
  } else {
    const std::string main = e.language == "python" ? "main.py" : "main.js";
    if (!e.files.contains(main)) return fmt::format("the example has no {}", main);
    for (const auto& [name, text] : e.files) {
      if (auto r = base::write_file(at / name, text); !r) return std::unexpected(r.error());
    }
    o.argv = {e.language == "python" ? "python3" : "node", main};
    o.cwd = at;
  }
  const auto r = base::run(o);
  std::error_code ec;
  fs::remove_all(at, ec);  // no part of the block: what is measured now does not have it
  if (!r) return std::unexpected(r.error());
  if (r->timed_out) return fmt::format("the example does not end in {} s: it shows the node and stops", limit.count());
  return r->exit_code == 0 ? "" : "the example fails\n" + build::why_failed({.output = r->output, .lines = {}}, tree);
}

}  // namespace

Result<Verified> verify(const Catalogue& c, const Node& n, std::string_view variant, const fs::path& folder, const VerifyOptions& o) {
  if (!n.block) return fail("shop", fmt::format("{} is a kit, it has no code of its own: verify its nodes", n.id));
  if (n.files_of(variant).empty()) return fail("shop", fmt::format("{} has no code in {}", n.id, variant));
  Verified out{n.id, std::string(variant), n.hash(variant), 0, {}, check_node(c, n)};
  TakeOptions how{.into = {}, .language = language_of(variant), .users = {}};
  if (const auto on = base_of(variant); !on.empty()) how.bases = {on};
  auto wrong = lay_alone(c, n, how, folder);
  if (!wrong) return std::unexpected(wrong.error());
  std::ranges::move(*wrong, std::back_inserter(out.problems));
  const auto example = example_of(n, variant);
  if (example.language == "cpp" && !example.files.empty()) {
    if (auto r = lay_example(c, n, example, folder); !r) return std::unexpected(r.error());
  }

  const auto cfg = project::load_config(folder);
  if (!cfg) return std::unexpected(cfg.error());
  auto index = analysis::Index::open(folder);
  if (!index) return std::unexpected(index.error());
  const auto analyzer = analysis::code_analyzer();
  if (auto r = (*index)->update({.analyzer = analyzer.get()}); !r) return std::unexpected(r.error());
  const auto book = guarantees::Book::open(**index, analyzer.get());
  if (!book) return std::unexpected(book.error());
  const auto* block = (*book)->schema().find(n.id);
  if (block == nullptr) return out;  // its card broke the schema
  for (const auto& i : (*index)->issues()) {  // what `karkas check` says of the block
    if (i.block == n.id) out.problems.push_back(i.str());
  }

  auto rig = build::make_rig(folder, *cfg);
  if (!rig) return std::unexpected(rig.error());
  const auto built = (*rig)->build();
  if (!built) return std::unexpected(built.error());
  if (!built->ok) {
    out.problems.push_back("it does not build\n" + built->summary);
    return out;
  }
  const auto tests = (*rig)->tests();
  if (!tests) return std::unexpected(tests.error());
  bool failed = false;
  std::vector<std::string> own;
  for (const auto& t : *tests) {
    if (!t.starts_with(block->dir + "/") && !t.starts_with(n.id + "/")) continue;
    own.push_back(t);
    const auto ran = (*rig)->run(t);
    if (!ran) return std::unexpected(ran.error());
    if (ran->passed) ++out.tests;
    else out.problems.push_back(fmt::format("{} fails\n{}", t, build::why_failed(*ran, (*rig)->tree())));
    failed |= !ran->passed;
  }
  if (failed) return out;
  if (!example.files.empty()) {
    const auto fault = run_example(example, (*rig)->tree(), folder / block->dir, o.example_time);
    if (!fault) return std::unexpected(fault.error());
    if (!fault->empty()) {
      out.problems.push_back(*fault);
      return out;
    }
  }

  build::Seen seen;
  for (const auto& g : block->gives) {
    const auto id = fmt::format("G{}", g.id);
    const auto ref = fmt::format("{}:{}.{}", n.id, g.part, id);
    if (o.on_step) o.on_step(ref);
    auto check = build::check_guarantee(**rig, (*book)->assembly(), ref, {.most = o.most, .others = own, .seen = &seen, .on_mutant = o.on_step});
    if (!check) {
      out.problems.push_back(fmt::format("{}: {}", id, check.error().message));
      continue;
    }
    if (check->killed + check->alive == 0) out.problems.push_back(id + ": its functions offer nothing to change, so nothing is known of its tests");
    else if (!project::tests_vouch(check->kill_rate(), check->noticed())) {
      out.problems.push_back(fmt::format("{}: its tests notice {} of {} small wrong changes, with the others {}: asked is half of them, or some and together four of five", id, check->killed,
                                         check->killed + check->alive, check->killed + check->elsewhere.size()));
    }
    out.gives.push_back(std::move(*check));
  }
  if (const double all = out.noticed(); all >= 0 && all < project::kAllEnough) {
    out.problems.push_back(fmt::format("its tests notice {:.0f}% of the small wrong changes in its code, {:.0f}% are asked", 100 * all, 100 * project::kAllEnough));
  }
  return out;
}

namespace {

// "" = the tests of this variant of `t` pass and its example, which works with the real blocks, runs.
Result<std::string> fails(const Catalogue& c, const Node& t, const std::string& variant, const fs::path& folder) {
  TakeOptions how{.into = {}, .language = language_of(variant), .users = {}};
  if (const auto on = base_of(variant); !on.empty()) how.bases = {on};
  const auto refused = lay_alone(c, t, how, folder);
  if (!refused) return std::unexpected(refused.error());
  if (!refused->empty()) return "it cannot be taken\n" + base::join(*refused, "\n");
  const auto cfg = project::load_config(folder);
  if (!cfg) return std::unexpected(cfg.error());
  const auto schema = project::load_schema(folder);
  if (!schema) return std::unexpected(schema.error());
  const auto* block = schema->find(t.id);
  if (block == nullptr) return std::string("it cannot be taken");
  const auto example = example_of(t, variant);
  if (example.language == "cpp" && !example.files.empty()) {
    if (const auto r = lay_example(c, t, example, folder); !r) return std::unexpected(r.error());
  }
  auto rig = build::make_rig(folder, *cfg);
  if (!rig) return std::unexpected(rig.error());
  const auto built = (*rig)->build();
  if (!built) return std::unexpected(built.error());
  if (!built->ok) return "it does not build\n" + built->summary;
  const auto tests = (*rig)->tests();
  if (!tests) return std::unexpected(tests.error());
  int failed = 0;
  std::string why;
  for (const auto& test : *tests) {
    if (!test.starts_with(block->dir + "/") && !test.starts_with(t.id + "/")) continue;
    const auto ran = (*rig)->run(test);
    if (!ran) return std::unexpected(ran.error());
    if (ran->passed) continue;
    if (failed++ == 0) why = fmt::format("{}\n{}", test, build::why_failed(*ran, (*rig)->tree()));
  }
  if (failed > 0) return fmt::format("{} fail{}\n{}", failed == 1 ? "1 test" : fmt::format("{} tests", failed), failed == 1 ? "s" : "", why);
  return example.files.empty() ? std::string() : run_example(example, (*rig)->tree(), folder / block->dir, VerifyOptions{}.example_time);
}

}  // namespace

Result<std::vector<std::string>> verify_takers(const Catalogue& c, const Node& n, const fs::path& folder, const std::vector<std::string>& languages) {
  std::vector<std::string> out;
  std::set<std::string> both;
  for (const auto& v : n.variants()) {
    if (languages.empty() || std::ranges::contains(languages, language_of(v))) both.insert(language_of(v));
  }
  for (const auto* t : takers(c, n.id)) {
    for (const auto& variant : t->variants()) {
      if (!both.contains(language_of(variant))) continue;
      const auto said = fails(c, *t, variant, folder / base::replace_all(t->id + "-" + variant, ".", "-"));
      if (!said) return std::unexpected(said.error());
      if (said->empty()) continue;
      const auto end = std::min(said->find('\n'), said->size());
      out.push_back(fmt::format("{} {}: {} with {} {}{}", t->id, variant, said->substr(0, end), n.id, n.version, said->substr(end)));
    }
  }
  return out;
}

double Verified::noticed() const {
  int seen = 0, all = 0;
  for (const auto& g : gives) {
    seen += g.killed + static_cast<int>(g.elsewhere.size());
    all += g.killed + g.alive;
  }
  return all == 0 ? -1 : static_cast<double>(seen) / all;
}

std::string to_text(const Verified& v) {
  auto out = fmt::format("{} ({}): {} test{}", v.node, v.variant, v.tests, v.tests == 1 ? " passes" : "s pass");
  if (const double all = v.noticed(); all >= 0) out += fmt::format(", they notice {:.0f}% of the small wrong changes in its code", 100 * all);
  out += "\n";
  for (const auto& g : v.gives) {
    const auto id = g.ref.substr(g.ref.rfind('.') + 1);
    if (g.killed + g.alive == 0) continue;
    out += fmt::format("  {}  {} of {} by its own tests ({:.0f}%){}\n", id, g.killed, g.killed + g.alive, 100 * g.kill_rate(), g.elsewhere.empty() ? "" : fmt::format(", {} more by others", g.elsewhere.size()));
    for (const auto& m : g.survivors) out += fmt::format("      noticed by none: {}:{}  {}\n", m.file, m.change.line, m.change.shown);
    if (g.kill_rate() >= project::kOwnEnough) continue;
    for (const auto& m : g.elsewhere) out += fmt::format("      noticed only by others: {}:{}  {}\n", m.file, m.change.line, m.change.shown);
  }
  for (const auto& p : v.problems) out += "  not to be believed yet: " + p + "\n";
  return out;
}

VoidResult keep(const Node& n, const Verified& v) {
  if (n.online) return fail("shop", fmt::format("{} came from the library in the internet, its files are not changed here: name the folder you work in, --folder", n.id));
  const auto file = fs::path(n.folder) / n.id / "node.ksl";
  const auto text = base::read_file(file);
  if (!text) return std::unexpected(text.error());
  std::string line = fmt::format("checked {} code={}", v.variant, v.code);
  if (const double all = v.noticed(); all >= 0) line += fmt::format(" all={:.2f}", all);
  for (const auto& g : v.gives) {
    if (g.killed + g.alive > 0) line += fmt::format(" {}={:.2f}", g.ref.substr(g.ref.rfind('.') + 1), g.kill_rate());
  }
  auto lines = base::split(*text, '\n', false);
  const auto older = std::ranges::find_if(lines, [&](const std::string& l) {
    const auto words = base::split_ws(l);
    return words.size() > 1 && words[0] == "checked" && words[1] == v.variant;
  });
  if (older != lines.end()) {
    *older = line;
  } else {  // after the last line of the record @node
    auto at = std::ranges::find_if(lines, [](const std::string& l) { return l.starts_with("@block"); });
    while (at != lines.begin() && base::trim(*(at - 1)).empty()) --at;
    lines.insert(at, line);
  }
  return base::write_file(file, base::join(lines, "\n"));
}

}  // namespace kk::shop
