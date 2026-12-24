#pragma once
// "All levels" and groups opened in place (ADR 0044): no layered route exists in that picture, so every line is routed around
// the blocks, between its real sockets; again when the picture changes.
#include <imgui.h>

#include <cstddef>
#include <map>
#include <string>
#include <vector>

#include "kk/gui/worker.hpp"
#include "pins.hpp"
#include "places.hpp"

namespace kk::gui {

class NestedRoutes {
 public:
  struct Ends {
    const std::string& key;  // of the line
    const Socket& from;
    const Socket& to;
  };
  // Not while the mouse holds something.
  void refresh(const Model& m, const Places& places, const std::vector<Ends>& lines);
  // The way of a line whose sockets are at `a` and `b`; nullptr when none was found, or not for these places yet.
  [[nodiscard]] const std::vector<ImVec2>* find(const std::string& key, ImVec2 a, ImVec2 b) const;

 private:
  std::map<std::string, std::vector<ImVec2>> routes_;
  std::size_t sig_ = 0;  // of the picture they were made for
};

}  // namespace kk::gui
