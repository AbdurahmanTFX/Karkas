#include "kk/edit/import.hpp"

#include "import_steps.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

ImportPlan Import::run() {
  read_files();
  if (files.empty()) return std::move(plan);
  find_modules();
  read_api();
  find_entry();
  find_links();
  make_groups();
  for (const auto& b : schema.blocks) taken.insert(b.id);
  give_ids(tree, "");
  for (auto m : live) write_card(m);
  write_group_purposes();
  finish_plan();
  return std::move(plan);
}

Result<ImportPlan> plan_import(const fs::path& root_in, const ImportOptions& opts) {
  auto root = base::normalize(root_in);
  auto schema = project::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  Import import(std::move(root), opts, std::move(*schema));
  return opts.whole ? import.run() : import.boxes();
}

std::string describe_plan(const ImportPlan& plan) {
  if (std::ranges::any_of(plan.blocks, [](const project::Block& b) { return b.box != project::Box::None; })) return describe_boxes(plan);
  std::string out;
  int entries = 0;
  int shared = 0;
  for (const auto& b : plan.blocks) {
    entries += b.kind == project::BlockKind::Entry ? 1 : 0;
    shared += b.kind == project::BlockKind::Shared ? 1 : 0;
  }
  out += fmt::format("{} groups, {} blocks with code (entry {}, shared {}), {} links, {} files\n\n", plan.groups, plan.leaves,
                     entries, shared, plan.links, plan.files.size());
  for (const auto& b : plan.blocks) {
    std::string indent(static_cast<std::size_t>(2 * (project::id_depth(b.id) - 1)), ' ');
    std::string head = indent + b.id;
    std::string kind(b.kind_name());
    if (b.kind == project::BlockKind::Group) {
      out += fmt::format("{:<34} {:<6} {}\n", head, kind, b.purpose.value);
      continue;
    }
    int fns = 0;
    for (const auto& p : b.ports) fns += p.dir == project::PortDir::Fn ? 1 : 0;
    out += fmt::format("{:<34} {:<6} fn {:<2} call {:<2} use {:<2} {}\n", head, kind, fns, b.calls.size(), b.uses.size(),
                       base::join(b.file_list(), " "));
  }
  if (!plan.skipped.empty()) out += "\nskipped folders: " + base::join(plan.skipped, ", ") + "\n";
  if (!plan.tests.empty()) {
    std::vector<std::string> shown(plan.tests.begin(), plan.tests.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(plan.tests.size(), 4)));
    out += fmt::format("\ntest programs left to the project's own suite: {} ({}{})\n", plan.tests.size(), base::join(shown, ", "),
                       plan.tests.size() > shown.size() ? ", ..." : "");
  }
  if (!plan.clustered.empty()) {
    out += "\nbig folders cut into groups by how their modules use each other (karkas import --no-cluster keeps them whole):\n";
    for (const auto& c : plan.clustered) out += "  " + c + "\n";
  }
  if (!plan.warnings.empty()) {
    out += "\nwarnings:\n";
    for (const auto& w : plan.warnings) out += "  " + w + "\n";
  }
  return out;
}

}  // namespace kk::edit
