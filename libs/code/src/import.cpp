#include "kk/code/import.hpp"

#include "import_steps.hpp"

#include <algorithm>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <fmt/format.h>
#include <string>
#include <utility>
#include <vector>

#include "kk/code/import.hpp"
#include "kk/core/error.hpp"
#include "kk/core/model.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"

namespace kk::code {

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

kk::Result<ImportPlan> plan_import(const fs::path& root_in, const ImportOptions& opts) {
  auto root = core::normalize(root_in);
  auto schema = core::load_schema(root);
  if (!schema) return std::unexpected(schema.error());
  return Import(std::move(root), opts, std::move(*schema)).run();
}

std::string describe_plan(const ImportPlan& plan) {
  std::string out;
  int entries = 0;
  int shared = 0;
  for (const auto& b : plan.blocks) {
    entries += b.kind == core::BlockKind::Entry ? 1 : 0;
    shared += b.kind == core::BlockKind::Shared ? 1 : 0;
  }
  out += fmt::format("{} groups, {} blocks with code (entry {}, shared {}), {} links, {} files\n\n", plan.groups, plan.leaves,
                     entries, shared, plan.links, plan.files.size());
  for (const auto& b : plan.blocks) {
    std::string indent(static_cast<std::size_t>(2 * (core::id_depth(b.id) - 1)), ' ');
    std::string head = indent + b.id;
    std::string kind(b.kind_name());
    if (b.kind == core::BlockKind::Group) {
      out += fmt::format("{:<34} {:<6} {}\n", head, kind, b.purpose.value);
      continue;
    }
    int fns = 0;
    for (const auto& p : b.ports) fns += p.dir == core::PortDir::Fn ? 1 : 0;
    out += fmt::format("{:<34} {:<6} fn {:<2} call {:<2} use {:<2} {}\n", head, kind, fns, b.calls.size(), b.uses.size(),
                       core::join(b.file_list(), " "));
  }
  if (!plan.skipped.empty()) out += "\nskipped folders: " + core::join(plan.skipped, ", ") + "\n";
  if (!plan.tests.empty()) {
    std::vector<std::string> shown(plan.tests.begin(), plan.tests.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(plan.tests.size(), 4)));
    out += fmt::format("\ntest programs left to the project's own suite: {} ({}{})\n", plan.tests.size(), core::join(shown, ", "),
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

}  // namespace kk::code
