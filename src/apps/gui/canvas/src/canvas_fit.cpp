// Fitting the schema into the part of the canvas that no panel covers (ADR 0021). The canvas
// spans the whole work area and the panels lie on it, so "fit to view" of the node editor would
// put blocks under them; here the view is computed so that the blocks fill the free part.
#include <imgui_node_editor_internal.h>

#include <algorithm>

#include "kk/gui/anim.hpp"
#include "kk/gui/canvas_fit.hpp"

namespace kk::gui {

namespace {

using Context = ax::NodeEditor::Detail::EditorContext;

// The canvas shows `size` of the schema around `middle` from now on, all of its two sides.
void show(Context& ctx, ImVec2 middle, ImVec2 size) {
  // NavigateTo(..., zoomIn) grows the rectangle by 5% of its larger side on every side
  // (c_NavigationZoomMargin 0.1 / 2): pass the one that grows into exactly the view.
  constexpr float k = 0.05f;
  float w = 0;
  float h = 0;
  if (size.x >= size.y) {
    w = size.x / (1 + 2 * k);
    h = size.y - 2 * k * w;
  } else {
    h = size.y / (1 + 2 * k);
    w = size.x - 2 * k * h;
  }
  if (w <= 0 || h <= 0) {
    ax::NodeEditor::NavigateToContent(0.0f);
    return;
  }
  ctx.NavigateTo(ImRect(ImVec2(middle.x - w / 2, middle.y - h / 2), ImVec2(middle.x + w / 2, middle.y + h / 2)), true, 0.0f);
}

}  // namespace

void fit_canvas(ax::NodeEditor::EditorContext* editor, ImVec2 view_min, ImVec2 view_max, ImVec2 free_min, ImVec2 free_max, float max_zoom) {
  auto* ctx = reinterpret_cast<Context*>(editor);
  if (ctx == nullptr) return;
  const ImRect content = ctx->GetContentBounds();
  fit_canvas(editor, content.Min, content.Max, view_min, view_max, free_min, free_max, max_zoom);
}

void fit_canvas(ax::NodeEditor::EditorContext* editor, ImVec2 min, ImVec2 max, ImVec2 view_min, ImVec2 view_max, ImVec2 free_min, ImVec2 free_max, float max_zoom) {
  auto* ctx = reinterpret_cast<Context*>(editor);
  if (ctx == nullptr) return;
  const ImRect content(min, max);
  float vw = view_max.x - view_min.x;
  float vh = view_max.y - view_min.y;
  // Insets of the free part inside the canvas (screen pixels).
  float l = std::clamp(free_min.x - view_min.x, 0.0f, vw);
  float r = std::clamp(view_max.x - free_max.x, 0.0f, vw);
  float t = std::clamp(free_min.y - view_min.y, 0.0f, vh);
  float b = std::clamp(view_max.y - free_max.y, 0.0f, vh);
  float fw = vw - l - r;
  float fh = vh - t - b;
  if (content.GetWidth() <= 0 || content.GetHeight() <= 0 || fw < 60 || fh < 60 || vw <= 0 || vh <= 0) {
    ax::NodeEditor::NavigateToContent(0.0f);
    return;
  }
  constexpr float kMargin = 0.06f;  // of the content, on each side
  float zoom = std::min(fw / (content.GetWidth() * (1 + 2 * kMargin)), fh / (content.GetHeight() * (1 + 2 * kMargin)));
  zoom = std::clamp(zoom, 0.02f, max_zoom);
  // The content's center lands in the free part's.
  const ImVec2 c = content.GetCenter();
  show(*ctx, ImVec2(c.x + (r - l) / (2 * zoom), c.y + (b - t) / (2 * zoom)), ImVec2(vw / zoom, vh / zoom));
}

void TextZoom::follow(ax::NodeEditor::EditorContext* editor, float text_scale) {
  auto* ctx = reinterpret_cast<Context*>(editor);
  if (ctx == nullptr) return;
  if (scale_ == 0) scale_ = text_scale;
  // The slider and the panels around the canvas come to rest first: when the canvas has another size the editor goes back to what it has shown.
  const ImVec2 size = ctx->GetRect().GetSize();
  if (text_scale != asked_ || size.x != size_.x || size.y != size_.y) wait_ = 3;
  asked_ = text_scale;
  size_ = size;
  if (text_scale == scale_) return;
  anim::keep_moving();
  if (--wait_ > 0) return;
  const ImRect view = ctx->GetViewRect();
  const float factor = text_scale / scale_;
  scale_ = text_scale;
  show(*ctx, view.GetCenter(), ImVec2(view.GetWidth() / factor, view.GetHeight() / factor));
}

// The node editor drags blocks (and draws new links from points) with its drag button and has no
// other switch for it. Locked, the drag button is one the editor never presses its items with (it
// emits them for the select, navigate and context buttons only, 0 to 2), so a press on a block
// selects it and nothing moves. A double click on a block is then seen by the caller (the editor
// reports double clicks of the drag button).
void lock_canvas(ax::NodeEditor::EditorContext* editor, bool locked) {
  auto* ctx = reinterpret_cast<Context*>(editor);
  if (ctx == nullptr) return;
  auto& cfg = const_cast<ax::NodeEditor::Detail::Config&>(ctx->GetConfig());  // the editor's own copy
  cfg.DragButtonIndex = locked ? ImGuiMouseButton_COUNT - 1 : ImGuiMouseButton_Left;
}

}  // namespace kk::gui
