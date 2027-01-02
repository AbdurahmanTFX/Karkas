#include "import_steps.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fmt/format.h>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/analysis/signature.hpp"
#include "kk/base/cluster.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

void collapse(Node& n) {
  for (auto& [k, g] : n.groups) {
    collapse(g);
    while (g.modules.empty() && g.groups.size() == 1) {
      Node inner = std::move(g.groups.begin()->second);
      g = std::move(inner);
    }
  }
}

// The first word of a module's name, when it is one that says something.
std::string first_word(const std::string& name) {
  auto w = name.substr(0, name.find('_'));
  return w.size() >= 3 ? w : std::string();
}

using Weights = std::map<std::pair<int, int>, double>;

// How much the modules of a folder use each other: includes 1, calls 2, a shared first name word 0.5.
Weights weights_between(const std::vector<Module>& mods, const std::vector<std::size_t>& modules, std::map<std::size_t, int>& local) {
  for (std::size_t i = 0; i < modules.size(); ++i) local[modules[i]] = static_cast<int>(i);
  Weights weight;
  auto add = [&](int a, int b, double w) {
    if (a != b) weight[{std::min(a, b), std::max(a, b)}] += w;
  };
  for (auto m : modules) {
    for (auto t : mods[m].includes) {
      if (auto it = local.find(t); it != local.end()) add(local[m], it->second, 1.0);
    }
    for (const auto& [t, port] : mods[m].calls) {
      if (auto it = local.find(t); it != local.end()) add(local[m], it->second, 2.0);
    }
  }
  for (std::size_t i = 0; i < modules.size(); ++i) {
    auto wi = first_word(mods[modules[i]].name);
    for (std::size_t j = i + 1; j < modules.size() && !wi.empty(); ++j) {
      if (first_word(mods[modules[j]].name) == wi) add(static_cast<int>(i), static_cast<int>(j), 0.5);
    }
  }
  return weight;
}

// A sub-group is named by the first word its modules share, else by its most connected module.
std::string group_name(const std::vector<Module>& mods, const std::vector<std::size_t>& members, const Weights& weight, const std::map<std::size_t, int>& local) {
  std::string name = first_word(mods[members.front()].name);
  for (auto m : members) {
    if (first_word(mods[m].name) != name) name.clear();
  }
  if (name.empty()) {
    double best = -1;
    for (auto m : members) {
      double deg = 0;
      for (const auto& [ab, w] : weight) {
        if (ab.first == local.at(m) || ab.second == local.at(m)) deg += w;
      }
      if (deg > best) {
        best = deg;
        name = mods[m].name;
      }
    }
  }
  return name;
}

}  // namespace

// Includes resolve relative to the file, otherwise by a unique path suffix
// (the same rules as the drift check, so the new schema has no D02 right away).
void Import::find_links() {
  std::set<std::string> all_paths;
  std::map<std::string, std::size_t> file_index;
  for (std::size_t i = 0; i < files.size(); ++i) {
    all_paths.insert(files[i].path);
    file_index[files[i].path] = i;
  }
  auto resolve = [&](const SourceFile& from, const analysis::RefFact& r) -> std::vector<std::size_t> {
    if (from.build) {  // the build knows where it looks (docs/adr/0133)
      const auto it = from.build->includes.find(r.system ? "<" + r.target + ">" : "\"" + r.target + "\"");
      if (it != from.build->includes.end()) {
        std::vector<std::size_t> out;
        for (const auto& p : it->second) out.push_back(file_index.at(p));
        return out;
      }
    }
    auto rel = (fs::path(from.path).parent_path() / r.target).lexically_normal().generic_string();
    if (all_paths.contains(rel)) return {file_index[rel]};
    if (r.system) return {};
    std::optional<std::size_t> hit;
    int n = 0;
    for (const auto& p : all_paths) {
      if (p == r.target || p.ends_with("/" + r.target)) {
        hit = file_index[p];
        ++n;
      }
    }
    return n == 1 ? std::vector{*hit} : std::vector<std::size_t>();
  };
  const auto& common = analysis::common_call_names();
  const analysis::PathIndex path_index(std::vector<std::string>(all_paths.begin(), all_paths.end()));
  for (auto m : live) {
    auto& mod = mods[m];
    for (auto i : mod.files) {
      for (const auto& r : files[i].facts.refs) {
        std::vector<std::size_t> targets;
        if (r.kind == "include") {
          targets = resolve(files[i], r);
        } else if (r.kind == "import") {
          if (const auto* lang = project::language_of(files[i].path)) {
            for (const auto& p : analysis::resolve_import(*lang, files[i].path, r.target, path_index)) targets.push_back(file_index[p]);
          }
        }
        for (auto t : targets) {
          auto tm = module_of_file[t];
          if (tm != m && tm != entry) mod.includes.insert(tm);
        }
      }
    }
  }
  for (auto m : live) {
    auto& mod = mods[m];
    for (auto i : mod.files) {
      for (const auto& r : files[i].facts.refs) {
        if (r.kind != "call" || mod.own.contains(r.target)) continue;
        bool linked = false;
        for (auto t : mod.includes) {
          auto it = mods[t].fns.find(r.target);
          if (it == mods[t].fns.end()) continue;
          mod.calls.emplace(t, it->second);
          linked = true;
        }
        if (linked || common.contains(r.target)) continue;
        std::vector<std::size_t> owners;
        for (auto t : live) {
          if (t != m && t != entry && mods[t].fns.contains(r.target)) owners.push_back(t);
        }
        if (owners.size() == 1) mod.calls.emplace(owners[0], mods[owners[0]].fns[r.target]);
      }
    }
  }
  // Kinds: header-only modules that call nothing are shared (types, constants, inline helpers).
  for (auto m : live) {
    auto& mod = mods[m];
    if (m == entry) {
      mod.kind = project::BlockKind::Entry;
    } else if (!has(mod, false) && mod.calls.empty()) {
      mod.kind = project::BlockKind::Shared;
    }
  }
}

// Groups from areas: a leading src/ is dropped, chains of single subfolders fold; a big folder is clustered.
void Import::make_groups() {
  for (auto m : live) {
    auto parts = base::split(mods[m].area, '/');
    if (!parts.empty()) {
      auto first = base::to_lower(parts.front());
      if (first == "src" || first == "source" || first == "sources") parts.erase(parts.begin());
    }
    Node* n = &tree;
    for (const auto& p : parts) {
      auto key = base::to_ident(p);
      n = &n->groups[key.empty() ? "group" : key];
    }
    n->modules.push_back(m);
  }
  collapse(tree);
  while (tree.modules.empty() && tree.groups.size() == 1) {
    Node inner = std::move(tree.groups.begin()->second);
    tree = std::move(inner);
  }
  if (opts.cluster) cluster(tree, "");
}

// Clustering (docs/adr/0060): a big folder is cut into sub-groups of modules that use each other much
// and the rest little — Leiden over weights_between().
void Import::cluster(Node& n, const std::string& where) {
  auto lines_of = [&](std::size_t m) {
    std::size_t count = 0;
    for (auto i : mods[m].files) count += static_cast<std::size_t>(std::count(files[i].text.begin(), files[i].text.end(), '\n'));
    return count;
  };
  for (auto& [key, g] : n.groups) cluster(g, where.empty() ? key : where + "/" + key);
  std::size_t lines = 0;
  for (auto m : n.modules) lines += lines_of(m);
  if (n.modules.size() < 4 || (n.modules.size() < opts.cluster_min_modules && lines < opts.cluster_min_lines)) return;
  std::map<std::size_t, int> local;
  const auto weight = weights_between(mods, n.modules, local);
  std::vector<base::WeightedEdge> edges;
  for (const auto& [ab, w] : weight) edges.push_back({ab.first, ab.second, w});
  auto community = base::leiden(static_cast<int>(n.modules.size()), edges);
  std::map<int, std::vector<std::size_t>> members;
  for (std::size_t i = 0; i < n.modules.size(); ++i) members[community[i]].push_back(n.modules[i]);
  int groups = 0;
  for (const auto& [c, ms] : members) groups += ms.size() >= 2 ? 1 : 0;
  if (groups == 0 || (groups == 1 && members.size() == 1)) return;  // nothing to cut
  std::vector<std::size_t> alone;
  int made = 0;
  for (const auto& [c, ms] : members) {
    if (ms.size() < 2) {
      alone.push_back(ms.front());
      continue;
    }
    const std::string name = group_name(mods, ms, weight, local);
    std::string key = base::to_ident(name);
    if (key.empty()) key = "part";
    for (int k = 2; n.groups.contains(key); ++k) key = fmt::format("{}_{}", base::to_ident(name), k);
    Node sub;
    sub.modules = ms;
    n.groups.emplace(key, std::move(sub));
    ++made;
  }
  plan.clustered.push_back(fmt::format("{}: {} modules -> {} groups{}", where.empty() ? std::string("(top)") : where,
                                       n.modules.size(), made, alone.empty() ? std::string() : fmt::format(" (+ {} alone)", alone.size())));
  n.modules = alone;
}

}  // namespace kk::edit
