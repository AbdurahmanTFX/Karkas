#pragma once
// The points where lines attach to a block. The shape tells the kind of line: circle data, diamond event, square a function
// others call, arrow a call (block point), open diamond use, double ring state.
#include <imgui.h>

namespace kk::gui {

enum class SocketShape { Circle, Diamond, Square, Arrow, Use, State };

struct SocketLook {
  SocketShape shape = SocketShape::Circle;
  ImVec4 color;
  float radius = 3.0f;
  bool used = false;   // it has a line: drawn filled
  bool input = false;  // an arrow points into the block
  bool dim = false;
};

ImVec2 side_dir(char side);  // out of a block at 'L', 'R', 'T', 'B'

void draw_socket(ImDrawList* dl, ImVec2 c, char side, const SocketLook& look);

}  // namespace kk::gui
