#pragma once
// What the node editor has no function for (canvas_fit.cpp): fitting into a part of its canvas, following the size of the text, and locking.
#include <imgui.h>

namespace ax::NodeEditor {
struct EditorContext;
}  // namespace ax::NodeEditor

namespace kk::gui {

// Fits the blocks of `editor` into the screen part [free_min, free_max] of its canvas
// [view_min, view_max] (panels cover the rest), zooming in at most to `max_zoom`.
void fit_canvas(ax::NodeEditor::EditorContext* editor, ImVec2 view_min, ImVec2 view_max, ImVec2 free_min, ImVec2 free_max, float max_zoom);
// The same for the part [min, max] of the schema, before its blocks were drawn: the first frame shows them there.
void fit_canvas(ax::NodeEditor::EditorContext* editor, ImVec2 min, ImVec2 max, ImVec2 view_min, ImVec2 view_max, ImVec2 free_min, ImVec2 free_max, float max_zoom);
// Locked: blocks of `editor` are not dragged and its points do not start new links; selecting and
// moving the view stay (ADR 0045).
void lock_canvas(ax::NodeEditor::EditorContext* editor, bool locked);

// The schema grows and shrinks with the text of the window (theme::text_scale); what is in the middle of the canvas stays there.
class TextZoom {
 public:
  void follow(ax::NodeEditor::EditorContext* editor, float text_scale);  // once in a frame of the schema
  void fitted(float text_scale) { scale_ = text_scale; }                 // the view was fitted at this size of the text

 private:
  float scale_ = 0;     // the schema is shown for this one
  float asked_ = 0;     // and what the last frame asked for
  ImVec2 size_{0, 0};   // of the canvas in the last frame
  int wait_ = 0;        // frames
};

}  // namespace kk::gui
