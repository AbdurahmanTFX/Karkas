#include "kk/shop/proving.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <memory>
#include <utility>

#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/rig.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/init.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/config.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/taking.hpp"

namespace kk::shop {

namespace fs = std::filesystem;

namespace {

// A project with this node and what it works with, nothing else. What was said on the way goes to `problems`.
VoidResult project_of(const Catalogue& c, const Node& n, std::string_view variant, const fs::path& root, std::vector<std::string>& problems) {
  if (auto r = edit::init_project(root, "", edit::ProjectKind::Code, language_of(variant), {.write_claude = false}); !r) return std::unexpected(r.error());
  const auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  TakeOptions how;
  if (const auto on = base_of(variant); !on.empty()) how.bases = {on};
  const auto plan = plan_take(*schema, c, {n.id}, how);
  if (!plan) return std::unexpected(plan.error());
  const auto lines = edit::parse_diff(plan->diff);
  if (!lines) return std::unexpected(lines.error());
  const auto applied = edit::apply_diff(root, *lines);
  if (!applied) return std::unexpected(applied.error());
  for (const auto& i : applied->issues) problems.push_back(i.str());
  if (!applied->issues.empty()) return {};
  const auto laid = lay_code(root, c);
  if (!laid) return std::unexpected(laid.error());
  for (const auto& note : laid->notes) {
    if (note.starts_with(n.id + ":")) problems.push_back(note);
  }
  return {};
}

}  // namespace

Result<Verified> verify(const Catalogue& c, const Node& n, std::string_view variant, const fs::path& folder, const VerifyOptions& o) {
  if (!n.block) return fail("shop", fmt::format("{} is a kit, it has no code of its own: verify its nodes", n.id));
  if (n.files_of(variant).empty()) return fail("shop", fmt::format("{} has no code in {}", n.id, variant));
  Verified out{n.id, std::string(variant), n.hash(variant), 0, {}, check_node(c, n)};
  if (auto r = project_of(c, n, variant, folder, out.problems); !r) return std::unexpected(r.error());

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
  if (n.folder.empty()) return fail("shop", fmt::format("{} came with Karkas, there is no file to write to: name its folder in [shop] folders", n.id));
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
