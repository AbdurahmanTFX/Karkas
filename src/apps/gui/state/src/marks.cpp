#include "kk/gui/marks.hpp"

#include <filesystem>
#include <string>
#include <system_error>

#include "kk/base/paths.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/remarks.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/team.hpp"

namespace fs = std::filesystem;

namespace kk::gui {

void Marks::refresh_pins(const Model& m) {
  if (pin_counts_serial_ == m.serial && pin_counts_version_ == pins_version_) return;
  pin_counts_serial_ = m.serial;
  pin_counts_version_ = pins_version_;
  pin_counts_.clear();
  auto count = [&](const std::string& id, const fs::path& file) {
    auto text = base::read_file(file);
    if (!text) return;
    if (auto pins = project::parse_pins(*text, file.string()); pins && !pins->empty()) pin_counts_[id] = static_cast<int>(pins->size());
  };
  std::error_code ec;
  if (fs::exists(s_.root / "pins.ksl", ec)) count("", s_.root / "pins.ksl");
  for (const auto& b : m.snap->blocks) {
    if (!b.dir.empty() && fs::exists(s_.root / b.dir / "pins.ksl", ec)) count(b.id, s_.root / b.dir / "pins.ksl");
  }
}

int Marks::pins(const std::string& block) const {
  auto it = pin_counts_.find(block);
  return it == pin_counts_.end() ? 0 : it->second;
}

void Marks::refresh_remarks(const Model& m) {
  if (remark_counts_serial_ == m.serial && remark_counts_version_ == remarks_version_) return;
  remark_counts_serial_ = m.serial;
  remark_counts_version_ = remarks_version_;
  remark_counts_.clear();
  if (auto rs = project::load_remarks(s_.root)) {
    for (const auto& [b, n] : project::open_remarks_by_block(*rs)) remark_counts_[b] += n;
  }
  if (auto qs = project::load_requests(s_.root)) {
    for (const auto& [b, n] : project::pending_requests_by_block(*qs)) remark_counts_[b] += n;
  }
  owners_.clear();
  if (auto team = project::load_team(s_.root); team && team->has_value()) {
    for (const auto& a : (*team)->assignments) owners_.emplace_back(a.block, a.member);
  }
}

std::string Marks::owner_of(const std::string& block) const {
  for (const auto& [root, member] : owners_) {
    if (block == root || project::Schema::is_under(root, block)) return member;
  }
  return {};
}

int Marks::remarks(const std::string& block) const {
  auto it = remark_counts_.find(block);
  return it == remark_counts_.end() ? 0 : it->second;
}

}  // namespace kk::gui
