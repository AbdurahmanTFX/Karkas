#pragma once
// What of the project the level shows: the visible blocks ("units") and which of them stands for a block that is not seen
// itself. Worked out once per model, looked up every frame.
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class Units {
 public:
  // `direct_only`: links a longer path already shows are hidden (ADR 0058).
  void refresh(const Model& m, bool show_use, bool direct_only);

  [[nodiscard]] const std::unordered_set<std::string>& all() const { return units_; }
  [[nodiscard]] bool contains(const std::string& id) const { return units_.contains(id); }
  const std::string& of(const std::string& id);  // the block itself or the closest one it is inside of; "" when none is shown
  [[nodiscard]] bool hidden(const std::string& a, const std::string& b) const { return direct_only_ && transitive_.contains({a, b}); }
  [[nodiscard]] bool port_used(const std::string& unit, const std::string& port) const { return port_used_.contains(unit + ":" + port); }

 private:
  void find_transitive(const Model& m);
  void find_used_ports(const Model& m);

  std::uint64_t serial_ = ~0ULL;
  const void* snap_ = nullptr;
  bool show_use_ = false;
  bool direct_only_ = false;
  std::unordered_set<std::string> units_;
  std::unordered_map<std::string, std::string> unit_of_;
  std::set<std::pair<std::string, std::string>> transitive_;  // pairs of units a longer path of the view connects
  std::unordered_set<std::string> port_used_;                 // "block:port" with a link: drawn filled, free ones are hollow
};

}  // namespace kk::gui
