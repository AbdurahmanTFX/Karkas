#pragma once
// The lines bent by the user (ADR 0022) or routed by "Arrange" (ADR 0042), by the key of the line; kept in .karkas/bends.json.
#include <imgui.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kk::gui {

class Bends {
 public:
  explicit Bends(std::filesystem::path file);  // reads it

  // The points a line passes through, as (u, v) in the frame of its ends (bend_point of line_shapes.hpp).
  std::map<std::string, std::vector<ImVec2>> points;
  std::set<std::string> ortho;  // lines routed by "Arrange": drawn with right angles

  // Bumped on every change: the plan of the lines is made again.
  [[nodiscard]] std::uint64_t version() const { return version_; }
  void changed() { ++version_; }
  void straighten(const std::string& key);  // forgets its points
  void save() const;

 private:
  std::filesystem::path file_;
  std::uint64_t version_ = 0;
};

}  // namespace kk::gui
