#pragma once
// What the node editor has no function for (canvas_fit.cpp): fitting into a part of its canvas, and locking.
#include <imgui.h>

namespace ax::NodeEditor {
struct EditorContext;
}  // namespace ax::NodeEditor

namespace kk::gui {

// Fits the blocks of `editor` into the screen part [free_min, free_max] of its canvas
// [view_min, view_max] (panels cover the rest), zooming in at most to `max_zoom`.
void fit_canvas(ax::NodeEditor::EditorContext* editor, ImVec2 view_min, ImVec2 view_max, ImVec2 free_min, ImVec2 free_max, float max_zoom);
// Locked: blocks of `editor` are not dragged and its points do not start new links; selecting and
// moving the view stay (ADR 0045).
void lock_canvas(ax::NodeEditor::EditorContext* editor, bool locked);

}  // namespace kk::gui
