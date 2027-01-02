#include "kk/edit/import.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fmt/format.h>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "import_steps.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/box.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

// All code of a project is one card, and each library of others one more (docs/adr/0124).
namespace kk::edit {

namespace fs = std::filesystem;

namespace {

bool is_licence(std::string name) {
  name = base::to_lower(name);
  return name.starts_with("license") || name.starts_with("licence") || name.starts_with("copying");
}

bool is_build_file(const std::string& name) {
  static const std::set<std::string> names = {"CMakeLists.txt", "configure", "Makefile", "meson.build", "package.json", "setup.py", "pyproject.toml", "Cargo.toml", "go.mod"};
  return names.contains(name);
}

struct Folder {
  std::vector<fs::path> folders;
  std::string licence;  // its text without white space, "" when there is none
  bool build = false;
};

Folder look_into(const fs::path& dir) {
  Folder out;
  std::error_code ec;
  for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); it != fs::directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (it->is_symlink(ec)) continue;
    const auto name = it->path().filename().string();
    if (it->is_directory(ec)) {
      out.folders.push_back(it->path());
    } else if (is_licence(name) && out.licence.empty()) {
      out.licence = base::read_file(it->path()).value_or("");
      std::erase_if(out.licence, [](unsigned char c) { return std::isspace(c) != 0; });
      if (out.licence.empty()) out.licence = "?";
    }
    out.build = out.build || is_build_file(name);
  }
  std::ranges::sort(out.folders);
  return out;
}

struct Search {
  const fs::path& root;
  std::string own;  // the licence of the project: a folder with the same one is a part of it
  std::vector<Foreign> found = {};

  void walk(const Folder& in, const std::string& name, int depth) {
    static const std::set<std::string> names = {"third_party", "3rdparty", "thirdparty", "external", "extern", "vendor", "vendored", "deps"};
    const bool shelf = name == "lib" || name == "libs";
    std::vector<fs::path> others;
    bool one = false;
    for (const auto& p : in.folders) {
      std::error_code ec;
      if (project::is_no_code_dir(p) || fs::exists(p / "block.ksl", ec)) continue;
      const auto called = p.filename().string();
      if (names.contains(base::to_lower(called))) {
        found.push_back({base::rel_str(root, p), "folders of this name hold the code of others"});
        continue;
      }
      const auto inside = look_into(p);
      if ((shelf || (inside.build && depth <= 3)) && !inside.licence.empty() && inside.licence != own) {
        found.push_back({base::rel_str(root, p), "it has a licence of its own"});
        one = true;
        continue;
      }
      if (name == "libs") others.push_back(p);
      walk(inside, called, depth + 1);
    }
    if (!one) return;
    for (const auto& p : others) {  // glad beside SDL
      const auto rel = base::rel_str(root, p);
      std::erase_if(found, [&](const Foreign& f) { return f.path.starts_with(rel + "/"); });
      found.push_back({rel, "it lies beside the libraries of others"});
    }
  }
};

project::Block box_card(std::string id, std::string purpose, std::string folder, bool open) {
  project::Block b;
  b.id = std::move(id);
  b.kind = project::BlockKind::Leaf;
  b.kind_text = scalar("leaf");
  b.thread = scalar("any");
  b.purpose = scalar(std::move(purpose));
  project::FilesDecl files;
  files.paths.push_back(std::move(folder));
  b.files.push_back(std::move(files));
  b.box = open ? project::Box::Open : project::Box::Closed;
  b.box_text = scalar(open ? "open" : "closed");
  return b;
}

std::string clean(std::string folder) {
  folder = std::string(base::trim(folder));
  while (folder.starts_with("./")) folder.erase(0, 2);
  while (folder.ends_with('/')) folder.pop_back();
  return folder;
}

}  // namespace

std::vector<Foreign> foreign_folders(const fs::path& root) {
  const auto top = look_into(root);
  Search s{root, top.licence};
  s.walk(top, "", 1);
  std::ranges::sort(s.found, {}, &Foreign::path);
  return std::move(s.found);
}

ImportPlan Import::boxes() {
  auto others = foreign_folders(root);
  for (const auto& e : opts.exclude) {
    const auto folder = clean(e);
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(root / folder, ec)) plan.warnings.push_back(fmt::format("--exclude {}: there is no such folder", e));
    else others.push_back({folder, "left out by you"});
  }
  std::vector<std::string> had;  // folders of the boxes there are, and of those made here
  bool open = false;
  for (const auto& b : schema.blocks) {
    taken.insert(b.id);
    open = open || b.box == project::Box::Open;
    for (const auto& f : b.folders()) {
      if (b.box == project::Box::Closed) had.push_back(f);
    }
  }
  std::ranges::sort(others, {}, &Foreign::path);  // an outer folder before the inner ones
  std::vector<project::Block> made;
  if (!open) made.push_back(box_card(unique_id("code"), "the code as it was found: nobody has cut it into blocks yet", "./", true));
  const auto* group = schema.find("foreign");
  const bool new_group = group == nullptr || group->kind != project::BlockKind::Group;
  const auto shelf = new_group ? unique_id("foreign") : "foreign";
  for (const auto& f : others) {
    const auto folder = f.path + "/";
    if (std::ranges::any_of(had, [&](const std::string& h) { return folder.starts_with(h); })) continue;
    had.push_back(folder);
    const auto name = fs::path(f.path).filename().string();
    auto ident = base::to_ident(name);
    made.push_back(box_card(unique_id(shelf + "." + (ident.empty() ? "lib" : ident)), name + ": code of others, nobody changes it here", folder, false));
    plan.foreign.push_back(f);
  }
  auto with = schema;
  with.blocks.insert(with.blocks.end(), made.begin(), made.end());
  project::fill_boxes(with);
  plan.left_out = project::left_out_of_boxes(with);
  bool any_closed = false;
  for (auto& b : with.blocks) {
    if (std::ranges::none_of(made, [&](const project::Block& m) { return m.id == b.id; }) || b.inside.empty()) continue;
    if (b.box == project::Box::Open) plan.files = b.inside;
    any_closed = any_closed || b.box == project::Box::Closed;
    ++plan.leaves;
    plan.blocks.push_back(std::move(b));
  }
  if (any_closed && new_group) {
    project::Block g;
    g.id = shelf;
    g.kind = project::BlockKind::Group;
    g.kind_text = scalar("group");
    g.purpose = scalar("libraries of others this project brought along");
    plan.blocks.push_back(std::move(g));
    ++plan.groups;
  }
  if (!plan.blocks.empty()) write_diff();
  return std::move(plan);
}

std::string describe_boxes(const ImportPlan& plan) {
  std::string out;
  const auto files = [](std::size_t n) { return fmt::format("{} file{}", n, n == 1 ? "" : "s"); };
  for (const auto& b : plan.blocks) {
    if (b.box == project::Box::Open) out += fmt::format("{}: one block over {}, nothing is checked inside it\n  kk_cut takes out what a task needs\n", b.id, files(b.inside.size()));
  }
  std::string closed;
  for (const auto& b : plan.blocks) {
    if (b.box != project::Box::Closed) continue;
    const auto folder = b.folders().front();
    const auto why = std::ranges::find_if(plan.foreign, [&](const Foreign& f) { return f.path + "/" == folder; });
    closed += fmt::format("  {:<28} {:<28} {:>11}  {}\n", b.id, folder, files(b.inside.size()), why == plan.foreign.end() ? "" : why->why);
  }
  if (!closed.empty()) out += "\nclosed, the code of others (is it yours? take its card away, and the folder is in the box):\n" + closed;
  if (!plan.left_out.empty()) out += "\nin no block:\n";
  constexpr std::size_t kMost = 8;
  for (std::size_t i = 0; i < plan.left_out.size() && i < kMost; ++i) out += fmt::format("  {}  {}\n", plan.left_out[i].path, plan.left_out[i].why);
  if (plan.left_out.size() > kMost) out += fmt::format("  {} more\n", plan.left_out.size() - kMost);
  if (!plan.warnings.empty()) {
    out += "\nwarnings:\n";
    for (const auto& w : plan.warnings) out += "  " + w + "\n";
  }
  return out;
}

}  // namespace kk::edit
