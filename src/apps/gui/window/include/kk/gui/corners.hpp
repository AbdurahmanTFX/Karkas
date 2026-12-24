#pragma once
// Two sizes in one drag (docs/adr/0071). ImGui resizes a free window by its sides and its two lower corners, and
// docked panels one border at a time. Here every corner of a free window can be pulled, and so can the place where
// the borders of docked panels meet: it moves both of them.

namespace kk::gui::corners {

// Right after ImGui::NewFrame(), before any window of the frame: what is under the mouse is taken before ImGui's own
// borders and title bars see it. `inside`: a window does not grow over the edge of the main window.
void begin_frame(bool inside);

}  // namespace kk::gui::corners
