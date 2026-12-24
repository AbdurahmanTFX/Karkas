#pragma once
// The handles of the line under the mouse: its bends (drag moves one, a double click removes it) and the middle of each piece
// (drag bends the line there), ADR 0022.
#include <imgui.h>

#include <cstddef>
#include <string>

#include "bends.hpp"
#include "line_shapes.hpp"

namespace kk::gui {

class BendHandles {
 public:
  explicit BendHandles(Bends& bends) : bends_(bends) {}

  static float radius(float zoom) { return 5.0f / zoom; }  // 5 px on screen

  [[nodiscard]] const std::string& dragged() const { return key_; }  // the line whose bend is dragged
  void drop();

  // A pressed handle holds the mouse: the editor neither pans nor selects meanwhile. `a`, `b`: the centers of its blocks.
  void draw(const std::string& key, ImVec2 a, ImVec2 b, const Mids& mids, ImVec4 color, float zoom);

  void begin_frame() { tip_.clear(); }
  [[nodiscard]] const std::string& tip() const { return tip_; }  // what the handle under the mouse does

 private:
  struct Look {
    ImVec2 a, b;
    float r, px;  // the radius of a handle, one pixel of the screen
    ImU32 color;
  };
  void drag(const Look& look);
  bool draw_bends(const std::string& key, const Look& look);  // false: one was removed
  void draw_mids(const std::string& key, const Mids& mids, const Look& look);
  void take(const std::string& key, std::size_t index, const std::string& label);

  Bends& bends_;
  std::string key_;
  int index_ = -1;     // the bend that is dragged
  std::string label_;  // the handle pressed (the same id each frame keeps it pressed)
  std::string tip_;
};

}  // namespace kk::gui
