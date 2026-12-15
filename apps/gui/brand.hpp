#pragma once
// The Karkas logo drawn as vectors (docs/adr/0071): sharp at any size and on any background.
#include <imgui.h>

namespace kk::gui {

// Centered at `c`, `size` px high. `work` 0..1: a light runs around the frame (agents at work, loading);
// below 0: none. `alpha` fades the whole logo.
void draw_logo(ImDrawList* dl, ImVec2 c, float size, float work = -1.0f, float alpha = 1.0f);

}  // namespace kk::gui
