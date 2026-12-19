#pragma once
// The groups opened in place: a frame around the blocks of each, its top edge a path bar where a click on a part closes that group.
#include <string>

#include "frame.hpp"

namespace kk::gui {

class State;

// Under lines and blocks; fills the header_hit, header_frame and frame_under of `f`.
void draw_group_frames(Frame& f, const State& s, const std::string& hover_unit);

}  // namespace kk::gui
