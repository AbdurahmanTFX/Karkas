// karkas shop (docs/adr/0096): ready blocks with tested code, chosen by words or by what they guarantee. What is taken is a change of the
// schema that waits for its approval like any other.
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "app.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/project_files.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/lattice.hpp"
#include "kk/shop/packing.hpp"
#include "kk/shop/proving.hpp"
#include "kk/shop/telling.hpp"

namespace kk::cli {

namespace {

// The project where there is one, for its [shop] folders; the shop can be read without any.
fs::path root_or_here(const App& app) {
  if (!app.project_opt.empty()) return base::normalize(app.project_opt);
  const auto root = project::find_project_root(fs::current_path());
  return root ? *root : fs::current_path();
}

shop::Catalogue catalogue(const fs::path& root, const std::vector<std::string>& folders) {
  auto c = shop::open_shop(root);
  for (const auto& f : folders) shop::add_folder(c, fs::absolute(f).lexically_normal());
  for (const auto& p : c.problems) std::cerr << "· " << p << "\n";
  return c;
}

const shop::Node& node_or_die(const shop::Catalogue& c, const std::string& id) {
  const auto n = shop::node_named(c, id);
  if (!n) die(n.error().message);
  return **n;
}

std::string common_text(const shop::Catalogue& c, const std::vector<std::string>& nodes) {
  if (!nodes.empty()) {
    for (const auto& id : nodes) (void)node_or_die(c, id);
    return shop::to_text(shop::common(c, nodes));
  }
  std::string out;
  for (const auto& f : shop::families(c)) out += shop::to_text(f);
  return out.empty() ? "no two nodes guarantee the same\n" : out;
}

// A project for one node, gone when it was measured.
struct Workshop {
  fs::path dir = fs::temp_directory_path() / fmt::format("karkas-shop-{}", std::chrono::steady_clock::now().time_since_epoch().count());
  Workshop() = default;
  Workshop(const Workshop&) = delete;
  Workshop& operator=(const Workshop&) = delete;
  ~Workshop() {
    std::error_code ec;
    fs::remove_all(dir, ec);
  }
};

struct Verify {
  std::vector<std::string> nodes, languages, bases;
  int most = 20;
  bool write = false;
};

int verify(const shop::Catalogue& c, const Verify& o) {
  std::vector<std::pair<const shop::Node*, std::string>> todo;
  const auto wanted = [](const std::vector<std::string>& of, const std::string& x) { return of.empty() || std::ranges::find(of, x) != of.end(); };
  const auto add = [&](const shop::Node& n, bool named) {
    for (const auto& v : n.variants()) {
      if (wanted(o.languages, shop::language_of(v)) && wanted(o.bases, shop::base_of(v)) && (named || n.noticed(v) < 0)) todo.emplace_back(&n, v);
    }
  };
  for (const auto& id : o.nodes) {
    const auto& n = node_or_die(c, id);
    const auto before = todo.size();
    add(n, true);
    if (todo.size() > before) continue;
    if (!n.block) die(fmt::format("{} is a kit, it has no code of its own: verify {}", id, base::join(n.takes, ", ")));
    die(fmt::format("{} has no code{}{}", id, o.languages.empty() ? "" : " in " + base::join(o.languages, ", "), o.bases.empty() ? "" : " on " + base::join(o.bases, ", ")));
  }
  if (o.nodes.empty()) std::ranges::for_each(c.nodes, [&](const auto& n) { add(n, false); });
  if (todo.empty()) std::cout << "every node was measured as it is now\n";
  int weak = 0;
  for (const auto& [n, variant] : todo) {
    const Workshop at;
    const auto v = shop::verify(c, *n, variant, at.dir, {.most = o.most, .on_step = [](std::string_view step) { std::cerr << "· " << step << "\n"; }});
    if (!v) {
      std::cerr << "karkas: " << v.error().message << "\n";
      return v.error().code == "cancelled" ? 130 : 1;
    }
    std::cout << shop::to_text(*v) << std::flush;
    if (!v->problems.empty()) ++weak;
    if (!o.write) continue;
    if (const auto kept = shop::keep(*n, *v); !kept) {
      std::cerr << "karkas: " << kept.error().message << "\n";
      return 1;
    }
  }
  return weak > 0 ? 1 : 0;
}

AutoRegister reg([](CLI::App& cli, App& app) {
  static std::vector<std::string> folders, nodes, needs, words;
  static std::string node, block, to, as;
  static bool russian = false;
  static Verify checks;
  static shop::Ask ask;

  auto* cmd = cli.add_subcommand("shop", "ready blocks with tested code (cache, login, job queue, ...): find one, take it into the project");
  cmd->require_subcommand(1);
  cmd->fallthrough();
  cmd->add_option("--folder", folders, "one more folder of nodes, beside those of [shop] folders");
  cmd->add_flag("--ru", russian, "the Russian texts");

  const auto says = [&app](const shop::Ask& a) {
    const auto root = root_or_here(app);
    out(shop::answer(root, catalogue(root, folders), a, "shop"));
  };
  cmd->add_subcommand("list", "every node, by group")->callback([says] { says({.russian = russian}); });

  auto* find = cmd->add_subcommand("find", "nodes by words, in any order: karkas shop find sign in");
  find->add_option("words", words, "what you look for")->required();
  find->callback([says] { says({.words = base::join(words, " "), .russian = russian}); });

  auto* show = cmd->add_subcommand("show", "one node: its functions, guarantees, the variants of its code and what its tests notice");
  show->add_option("node", node)->required();
  show->callback([says] { says({.node = node, .russian = russian}); });

  auto* pick = cmd->add_subcommand("pick", "the smallest choices of nodes that guarantee all of this: \"keeps(session)\" passwords.G1");
  pick->add_option("needs", needs, "claims, or guarantees of nodes")->required();
  pick->callback([says] { says({.needs = needs}); });

  auto* common = cmd->add_subcommand("common", "what these nodes guarantee in common; without names: every family of the shop");
  common->add_option("nodes", nodes);
  common->callback([&app] { std::cout << common_text(catalogue(root_or_here(app), folders), nodes); });

  auto* take = cmd->add_subcommand("take", "proposes the change (C-NNNN) that brings nodes into the project; karkas approve lays their code");
  take->add_option("nodes", ask.take, "nodes or a kit")->required();
  take->add_option("--into", ask.how.into, "a group of the project (default: the top level)");
  take->add_option("--lang", ask.how.language, "cpp | python | javascript, where the project has several or `lang auto`");
  take->add_option("--base", ask.how.bases, "what the code stands on, where a node has such a variant: sqlite (karkas shop show <node>). Several: --base sqlite --base argon2")
      ->allow_extra_args(false);
  take->add_option("--for", ask.how.users, "a block that calls them: it gets the link");
  take->add_flag("--anyway", ask.how.anyway, "into a project with imported code too: replacing code that works is your decision");
  take->callback([&app] {
    const auto root = app.root();
    out(shop::answer(root, catalogue(root, folders), ask, "human"));
  });

  auto* prove = cmd->add_subcommand("verify", "lays a node into an empty project, runs its tests there and changes its code in small wrong ways: do they notice");
  prove->add_option("nodes", checks.nodes, "default: every node that was not measured as it is now");
  prove->add_option("--lang", checks.languages, "only these languages");
  prove->add_option("--base", checks.bases, "only the variants that stand on this");
  prove->add_option("--most", checks.most, "changes a guarantee (default 20)");
  prove->add_flag("--write", checks.write, "keeps the result in the node.ksl of a node of a folder");
  prove->callback([&app] {
    stop_gently();
    if (const int code = verify(catalogue(root_or_here(app), folders), checks); code != 0) std::exit(code);
  });

  auto* pack = cmd->add_subcommand("pack", "a block of the project as a node: its card, code, tests and words go into a folder of nodes");
  pack->add_option("block", block)->required();
  pack->add_option("--to", to, "the folder of nodes")->required();
  pack->add_option("--as", as, "another name than the last one of the block");
  pack->callback([&app] {
    const auto root = app.root();
    auto c = shop::open_shop(root);
    if (fs::is_directory(to)) shop::add_folder(c, fs::absolute(to).lexically_normal());
    const auto p = shop::pack(root, block, to, c, as);
    if (!p) die(p.error().message);
    std::cout << shop::to_text(*p);
  });
});

}  // namespace

}  // namespace kk::cli
