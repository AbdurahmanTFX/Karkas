#pragma once
// The counts behind the marks of a block: its pins, open remarks, pending requests, and the member it is assigned to.
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "kk/gui/worker.hpp"

namespace kk::gui {

class State;

class Marks {
 public:
  explicit Marks(State& s) : s_(s) {}

  void refresh_pins(const Model& m);
  [[nodiscard]] int pins(const std::string& block) const;
  void refresh_remarks(const Model& m);
  [[nodiscard]] int remarks(const std::string& block) const;
  // Team mode (docs/adr/0065): the member a block is assigned to ("" = the organizer's), from team.ksl.
  [[nodiscard]] std::string owner_of(const std::string& block) const;
  void pins_changed() { ++pins_version_; }
  void remarks_changed() { ++remarks_version_; }
  [[nodiscard]] int pins_version() const { return pins_version_; }
  [[nodiscard]] int remarks_version() const { return remarks_version_; }
  [[nodiscard]] bool has_owners() const { return !owners_.empty(); }  // the project has a team

 private:
  State& s_;
  std::map<std::string, int> pin_counts_;
  std::uint64_t pin_counts_serial_ = ~0ULL;
  int pins_version_ = 0;  // bumped by every change of a pin made here
  int pin_counts_version_ = -1;
  std::map<std::string, int> remark_counts_;
  std::vector<std::pair<std::string, std::string>> owners_;
  std::uint64_t remark_counts_serial_ = ~0ULL;
  int remarks_version_ = 0;  // bumped by every change made here
  int remark_counts_version_ = -1;
};

}  // namespace kk::gui
