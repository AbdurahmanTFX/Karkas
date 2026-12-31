#include "import_steps.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fmt/format.h>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/signature.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

// "const std::string&" → "std::string"; drops qualifiers that say nothing about the data.
bool type_ok(std::string_view t) {
  if (t.empty()) return false;
  char c = t[0];
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == ':';
}

std::string cmake_std(const fs::path& root) {
  auto text = base::read_file(root / "CMakeLists.txt");
  if (!text) return {};
  std::smatch m;
  if (std::regex_search(*text, m, std::regex(R"(CMAKE_CXX_STANDARD\s+(\d+))"))) return m[1].str();
  if (std::regex_search(*text, m, std::regex(R"(cxx_std_(\d+))"))) return m[1].str();
  return {};
}

}  // namespace

project::Scalar scalar(std::string v) { return project::Scalar{std::move(v), {}, 0, 0, true}; }

std::string Import::unique_id(const std::string& base) {
  std::string id = base;
  for (int n = 2; taken.contains(id); ++n) id = fmt::format("{}_{}", base, n);
  taken.insert(id);
  return id;
}

// Ids (existing groups are reused, clashes get a suffix), and the cards of the groups.
void Import::give_ids(const Node& n, const std::string& prefix) {
  for (const auto& [key, g] : n.groups) {
    std::string want = prefix.empty() ? key : prefix + "." + key;
    const auto* existing = schema.find(want);
    std::string id;
    if (existing != nullptr && existing->kind == project::BlockKind::Group) {
      id = want;
    } else {
      id = unique_id(want);
      project::Block b;
      b.id = id;
      b.kind = project::BlockKind::Group;
      b.kind_text = scalar("group");
      group_cards.emplace_back(id, plan.blocks.size());
      plan.blocks.push_back(std::move(b));
      ++plan.groups;
    }
    give_ids(g, id);
  }
  for (auto m : n.modules) mods[m].id = unique_id(prefix.empty() ? mods[m].name : prefix + "." + mods[m].name);
}

// The first comment of the header, then of the source; "" when there is none.
std::string Import::purpose_of(const Module& mod) const {
  std::string purpose;
  for (bool header : {true, false}) {
    for (auto i : mod.files) {
      if (purpose.empty() && files[i].header == header) {
        const auto* lang = project::language_of(files[i].path);
        purpose = comment_purpose(files[i].split || lang == nullptr ? files[i].text : lead_comment(*lang, files[i].text));
      }
    }
  }
  return purpose;
}

// Functions other blocks call come first, then the rest in header order.
void Import::add_ports(std::size_t m, project::Block& b) const {
  const auto& mod = mods[m];
  if (mod.kind != project::BlockKind::Entry) {
    std::set<std::string> needed;
    for (auto other : live) {
      for (const auto& [t, port] : mods[other].calls) {
        if (t == m) needed.insert(port);
      }
    }
    std::vector<std::string> chosen;
    for (const auto& p : mod.port_order) {
      if (needed.contains(p)) chosen.push_back(p);
    }
    std::vector<std::string> rest;
    for (const auto& p : mod.port_order) {
      if (needed.contains(p)) continue;
      if (chosen.size() < opts.max_ports) {
        chosen.push_back(p);
      } else {
        rest.push_back(p);
      }
    }
    for (const auto& p : mod.port_order) {
      if (std::find(chosen.begin(), chosen.end(), p) == chosen.end()) continue;
      const auto* s = mod.port_of.at(p);
      auto sig = analysis::decode_signature(s->signature);
      project::Port port;
      port.dir = project::PortDir::Fn;
      port.name = p;
      for (const auto& [type, name] : sig.params) {
        auto t = analysis::card_type(type);
        port.params.push_back(type_ok(t) ? t : (name.empty() ? std::string("arg") : name));
      }
      // A language without types in the facts: as many "any" as the code has parameters (none when
      // it does not say, like a shell function or subcommand).
      if (s->signature.empty()) {
        for (int k = 0; k < s->params; ++k) port.params.emplace_back("any");
      }
      auto ret = analysis::card_type(sig.ret);
      if (type_ok(ret) && ret != "void") port.ret = ret;
      b.ports.push_back(std::move(port));
    }
    if (!rest.empty()) {
      std::vector<std::string> shown(rest.begin(), rest.begin() + static_cast<long>(std::min<std::size_t>(rest.size(), 8)));
      b.notes.push_back(project::TextItem{fmt::format("{} more public functions: {}{}", rest.size(), base::join(shown, ", "),
                                                   rest.size() > shown.size() ? ", …" : ""),
                                       {}, 0, 0});
    }
  } else if (!mod.port_order.empty()) {
    b.notes.push_back(project::TextItem{"public functions of the entry module are not ports: " + base::join(mod.port_order, ", "), {}, 0, 0});
  }
}

void Import::write_card(std::size_t m) {
  const auto& mod = mods[m];
  project::Block b;
  b.id = mod.id;
  b.kind = mod.kind;
  b.kind_text = scalar(std::string(project::to_string(mod.kind)));
  b.thread = scalar("main");
  project::FilesDecl fd;
  for (auto i : mod.files) {
    fd.paths.push_back(files[i].path);
    plan.files.push_back(files[i].path);
  }
  b.files.push_back(std::move(fd));
  std::string purpose = purpose_of(mod);
  bool placeholder = purpose.empty();
  if (placeholder) {
    std::string main_file = files[mod.files.front()].path;
    if (mod.kind == project::BlockKind::Entry) {
      purpose = entry_why == "main()" || entry_why.starts_with("if ")
                    ? fmt::format("entry point: {} in {}", entry_why, main_file)
                    : fmt::format("entry point: {}", main_file);
    } else if (!mod.types.empty()) {
      std::vector<std::string> t(mod.types.begin(), mod.types.begin() + static_cast<long>(std::min<std::size_t>(mod.types.size(), 3)));
      purpose = fmt::format("{} ({})", base::join(t, ", "), main_file);
    } else {
      purpose = fmt::format("code of {}", main_file);
    }
  }
  b.purpose = scalar(purpose);
  add_ports(m, b);
  if (!mod.types.empty()) b.notes.push_back(project::TextItem{"types: " + base::join(mod.types, ", "), {}, 0, 0});
  if (placeholder) b.notes.push_back(project::TextItem{"purpose was not found in comments: describe the block", {}, 0, 0});
  // Links.
  std::set<std::size_t> called;
  for (const auto& [t, port] : mod.calls) {
    if (mod.kind == project::BlockKind::Shared) break;
    b.calls.push_back(project::CallDecl{project::PortRef{mods[t].id, port}, "", "", "", {}, 0, 0});
    called.insert(t);
    ++plan.links;
  }
  for (auto t : mod.includes) {
    if (called.contains(t)) continue;
    b.uses.push_back(project::UseDecl{mods[t].id, {}, 0, 0});
    ++plan.links;
  }
  ++plan.leaves;
  plan.blocks.push_back(std::move(b));
}

// Group purposes: the folder and the names inside.
void Import::write_group_purposes() {
  for (const auto& [gid, idx] : group_cards) {
    std::vector<std::string> kids;
    std::string folder;
    for (auto m : live) {
      if (project::parent_id(mods[m].id) != gid && !project::Schema::is_under(gid, mods[m].id)) continue;
      if (project::parent_id(mods[m].id) == gid) kids.push_back(project::last_segment(mods[m].id));
      if (folder.empty()) {
        folder = mods[m].area;
      } else {
        while (!folder.empty() && !(mods[m].area == folder || mods[m].area.starts_with(folder + "/"))) {
          auto slash = folder.rfind('/');
          folder = slash == std::string::npos ? "" : folder.substr(0, slash);
        }
      }
    }
    for (const auto& [other, oi] : group_cards) {
      if (project::parent_id(other) == gid) kids.insert(kids.begin(), project::last_segment(other));
    }
    std::vector<std::string> shown(kids.begin(), kids.begin() + static_cast<long>(std::min<std::size_t>(kids.size(), 5)));
    plan.blocks[idx].purpose = scalar(fmt::format("{}: {}{}", folder.empty() ? "project root" : folder, base::join(shown, ", "),
                                                  kids.size() > shown.size() ? ", …" : ""));
  }
}

void Import::finish_plan() {
  if (entry == SIZE_MAX && !schema_has_entry()) {
    project::Block b;
    b.id = unique_id("app");
    b.kind = project::BlockKind::Entry;
    b.kind_text = scalar("entry");
    b.thread = scalar("main");
    b.purpose = scalar("composition root: no entry point (main(), __main__, index.*) found in the imported code");
    plan.warnings.push_back(fmt::format(
        "no main() or other entry point found: added an empty entry block '{}' (the schema needs exactly one)", b.id));
    plan.blocks.push_back(std::move(b));
  }
  write_diff();
}

void Import::write_diff() {
  std::stable_sort(plan.blocks.begin(), plan.blocks.end(), [](const project::Block& a, const project::Block& b) { return a.id < b.id; });
  for (const auto& b : plan.blocks) {
    auto text = project::write_block(b);
    for (const auto& line : base::split(text, '\n')) plan.diff.push_back(project::DiffLine{'+', line, 0});
  }
  std::sort(plan.files.begin(), plan.files.end());

  // Hints about project.ksl written by `karkas init` before the import.
  auto cxx = cmake_std(root);
  if (!cxx.empty() && schema.project.std.set && schema.project.std.value != "c++" + cxx) {
    plan.warnings.push_back(fmt::format("project.ksl says std {}, but CMakeLists.txt sets C++{}: fix project.ksl",
                                        schema.project.std.value, cxx));
  }
  for (const auto& r : schema.project.rules) {
    if (r.text == "blocks talk only through api/ headers" || r.text == "no exceptions across block boundaries, use Result<T>") {
      plan.warnings.push_back("project.ksl rule '" + r.text + "' comes from karkas init and may not hold for the existing code");
    }
  }
}

}  // namespace kk::edit
