#include "kk/gui/canvas.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_node_editor.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "arrange.hpp"
#include "bends.hpp"
#include "block_card.hpp"
#include "canvas_menus.hpp"
#include "dropping.hpp"
#include "frame.hpp"
#include "frame_profile.hpp"
#include "group_frames.hpp"
#include "kk/agents/prototype.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/canvas_fit.hpp"
#include "kk/gui/design.hpp"
#include "kk/gui/folder_map.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/marks.hpp"
#include "kk/gui/metrics.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/settings.hpp"
#include "kk/gui/sketch_layer.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/project/schema.hpp"
#include "line_plan.hpp"
#include "lines.hpp"
#include "manual_layout.hpp"
#include "node_text.hpp"
#include "schema_editor.hpp"
#include "schema_edits.hpp"
#include "units.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

namespace {

// In canvas units: the grid moves and zooms with the blocks, and thins out when zoomed out.
void draw_dot_grid(ImVec2 screen_min, ImVec2 screen_max) {
  const float zoom = std::max(0.02f, ed::GetCurrentZoom());
  float step = 24.0f;
  while (step * zoom < 15.0f) step *= 2.0f;
  const ImVec2 a = ed::ScreenToCanvas(screen_min);
  const ImVec2 b = ed::ScreenToCanvas(screen_max);
  if (b.x <= a.x || (b.x - a.x) / step >= 400.0f || (b.y - a.y) / step >= 400.0f) return;
  const float r = std::clamp(step * zoom * 0.032f, 0.6f, 1.2f) / zoom;
  const ImU32 dot = theme::with_alpha(theme::kBorderStrong, 0.75f);
  auto* dl = ImGui::GetWindowDrawList();
  for (float y = std::ceil(a.y / step) * step; y < b.y; y += step) {
    for (float x = std::ceil(a.x / step) * step; x < b.x; x += step) dl->AddRectFilled(ImVec2(x - r, y - r), ImVec2(x + r, y + r), dot);
  }
}

// The change shown over the schema: its new blocks stand in a column right of the others (not saved), or where they were dropped.
void place_ghosts(Frame& f, Dropping& dropping) {
  f.ghost.on = true;
  for (const auto& p : f.m.ghost.ports) f.ghost.ports[p.block].push_back(&p);
  float right = -FLT_MAX;
  float top = FLT_MAX;
  for (const auto& [id, b] : f.places) {
    right = std::max(right, b.b.x);
    top = std::min(top, b.a.y);
  }
  if (f.places.empty()) right = top = 0;
  float y = top;
  for (const auto& g : f.m.ghost.blocks) {
    // Shown at this level when its parent is the level or a group opened in place.
    if (const auto in = std::ranges::find(f.m.nested, g.id, &layout::Box::id); in != f.m.nested.end()) {  // its place is kept free
      if (in->group) continue;  // a frame around its blocks
      f.ghost.blocks.push_back(&g);
      const ImVec2 at(static_cast<float>(in->x), static_cast<float>(in->y));
      f.places["ghost:" + g.id] = {at, ImVec2(at.x + static_cast<float>(in->w), at.y + static_cast<float>(in->h))};
      continue;
    }
    const std::string parent = project::parent_id(g.id);
    const auto& open = f.m.req.expanded;
    if (parent != f.scope && !f.m.req.all_levels && std::find(open.begin(), open.end(), parent) == open.end()) continue;
    f.ghost.blocks.push_back(&g);
    const auto [w, h] = ghost_size(g.ports.size());
    Box box{ImVec2(right + 90, y), ImVec2(right + 90 + static_cast<float>(w), y + static_cast<float>(h))};
    dropping.place(f, g.id, &box);
    f.places["ghost:" + g.id] = box;
    y += static_cast<float>(h) + 30;
  }
}

}  // namespace

class Canvas::Impl {
 public:
  Impl(Canvas& canvas, State& s, NoteBook& book, Marks& marks, Design& design, SketchLayer& layer)
      : s_(s),
        book_(book),
        marks_(marks),
        design_(design),
        layer_(layer),
        bends_(s.root / ".karkas" / "bends.json"),
        layout_(s, editor_.get()),
        cards_{s, book, marks, layout_, plan_},
        lines_(s, bends_),
        edits_(s, design, layer),
        menus_(canvas, s, book, design, layer, bends_, edits_),
        arrange_(s, bends_, layout_),
        dropping_(s, layout_) {}

  void begin_frame(const Model& m) { layout_.begin_frame(m); }
  void draw(const Model& m);
  void draw_empty(const Model& m);
  void set_all_levels(bool on);
  void arrange_buttons(const Model& m) { arrange_.buttons(m); }
  [[nodiscard]] bool hovered() const { return hovered_; }
  void square_lines(bool on);
  void set_locked(bool on);

 private:
  // The steps of a frame. In the editor:
  void begin(Frame& f);
  void draw_schema(Frame& f);  // all of them up to its end
  void measure(Frame& f);  // where the blocks lie, and the lines between them
  void draw_sketch(const Frame& f);
  void take_double_click(Frame& f);
  void follow_selection(const Frame& f);
  void show_tips(const Frame& f);
  [[nodiscard]] std::string unit_under_mouse(const Frame& f) const;
  void fit_level(const Frame& f);
  void fit_if_asked();
  void set_cursor(const Frame& f);
  // After it:
  void take_background_click(const Frame& f);
  void take_clicks(const Frame& f);
  void open_in_place(const Frame& f, const std::string& group);
  void close_in_place(const Frame& f, const std::string& group);
  void change_layout(const Frame& f);

  State& s_;
  NoteBook& book_;
  Marks& marks_;
  Design& design_;
  SketchLayer& layer_;
  SchemaEditor editor_;
  Bends bends_;
  ManualLayout layout_;
  Units units_;
  LinePlan plan_;
  BlockCards cards_;
  Lines lines_;
  SchemaEdits edits_;
  CanvasMenus menus_;
  Arrange arrange_;
  Dropping dropping_;
  FrameProfile profile_;

  ImVec2 min_{0, 0}, max_{0, 0};  // the canvas on the screen
  bool hovered_ = false;          // the mouse is over the schema (it sets its own cursor)
  std::string fitted_view_;       // the level the view was fitted to
  TextZoom text_zoom_;
  std::string selected_;          // the selection the canvas shows (its own, or set from State::req.selected)
  std::string hover_unit_;        // block under the mouse on the schema (last frame)
  std::string hover_frame_;       // opened group whose path bar is under the mouse
  bool drag_from_node_ = false;   // the left drag started on a block (move cursor)
  bool locked_press_ = false;     // locked: the left press was on a block or a point (a hint while dragging)
};

void Canvas::Impl::draw(const Model& m) {
  using P = FrameProfile;
  profile_.start();
  if (s_.req.scope != m.req.scope) profile_.asked();
  Frame f(m, units_);
  begin(f);
  profile_.mark(P::kPrep);
  draw_schema(f);
  profile_.mark(P::kMenus);
  ed::End();
  profile_.mark(P::kEnd);
  take_background_click(f);
  ed::SetCurrentEditor(nullptr);
  take_clicks(f);
  dropping_.take(min_, max_);
  dropping_.ask(ImVec2(s_.room.free.min.x, s_.room.free.min.y + s_.room.chrome_h), s_.room.free.max);
  change_layout(f);
  if (!f.go_into.empty()) s_.enter(f.go_into);
  if (s_.req.scope != m.req.scope) profile_.asked();
  profile_.mark(P::kAfter);
  profile_.frame_done();
}

void Canvas::Impl::draw_schema(Frame& f) {
  using P = FrameProfile;
  const theme::SchemaText text;
  layout_.place_blocks(f.m);
  dropping_.settle(f);
  draw_dot_grid(min_, max_);
  measure(f);
  profile_.mark(P::kPlan);
  draw_group_frames(f, s_, hover_unit_);
  profile_.mark(P::kFrames);
  cards_.draw(f);
  s_.shown.layout = f.m.layout_key;
  profile_.mark(P::kBlocks);
  lines_.collect(f, plan_);
  profile_.mark(P::kLines);
  lines_.draw(f);
  profile_.mark(P::kArrows);
  draw_sketch(f);
  edits_.draw_link(f);
  edits_.take_deleted(f, lines_);
  take_double_click(f);
  follow_selection(f);
  {
    const OverSchema over;
    show_tips(f);
    menus_.open(f, lines_);
    menus_.draw(f, lines_);
    layer_.popups(f.m);
  }
  fit_if_asked();
  dropping_.aim(f);
  hover_unit_ = unit_under_mouse(f);  // the hover focus of the next frame
  hover_frame_ = f.header_frame;
  set_cursor(f);
}

void Canvas::Impl::begin(Frame& f) {
  // The canvas spans the whole work area; the toolbar (a child window) and the panels lie on
  // it, so only the editor window itself counts as the canvas under the mouse.
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  min_ = ImGui::GetCursorScreenPos();
  max_ = ImVec2(min_.x + avail.x, min_.y + avail.y);
  hovered_ = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(min_, max_);
  f.hovered = hovered_;
  f.locked = s_.locked();
  f.nested = !f.m.nested.empty();
  ed::SetCurrentEditor(editor_.get());
  editor_.use_colors();
  lock_canvas(editor_.get(), f.locked);
  fit_level(f);
  ed::Begin("schema");
  // The editor starts on its underlay channel: over the grid, under lines and blocks.
  f.underlay = ImGui::GetWindowDrawList()->_Splitter._Current;
  units_.refresh(f.m, s_.req.show_use, s_.shown.direct_only);
  f.lit = find_highlight(s_, f.m, units_, hover_unit_, hover_frame_);
  marks_.refresh_pins(f.m);
  marks_.refresh_remarks(f.m);
}

void Canvas::Impl::measure(Frame& f) {
  f.places.reserve(f.m.graph.nodes.size() * 2);
  for (const auto& n : f.m.graph.nodes) {
    const auto nid = hid("node:" + n.id);
    ImVec2 p = ed::GetNodePosition(nid);
    ImVec2 size = ed::GetNodeSize(nid);
    if (p.x >= FLT_MAX * 0.5f || size.x <= 0) {  // not drawn yet
      auto it = f.m.level.pos.find(n.id);
      p = it != f.m.level.pos.end() ? ImVec2(static_cast<float>(it->second.x), static_cast<float>(it->second.y)) : ImVec2(0, 0);
      const auto [w, h] = layout_.size(f.m, n.id);
      size = ImVec2(w, h);
    }
    f.places[n.id] = Box{p, ImVec2(p.x + size.x, p.y + size.y)};
  }
  if (s_.lit.ghost && !f.m.req.change.empty() && f.m.ghost.id == f.m.req.change && !f.m.ghost.empty()) place_ghosts(f, dropping_);
  plan_.refresh({f.m, units_, f.places, bends_, f.ghost, s_.req.show_use, s_.shown.direct_only, f.nested});
}

// The prototype of this level (ADR 0035): ghost blocks and dependencies the human sketches.
void Canvas::Impl::draw_sketch(const Frame& f) {
  if (!s_.design || design_.sketch.scope != f.scope) {
    layer_.hide();
    return;
  }
  for (const auto& [id, to] : layer_.take_realized()) layout_.move(id, to);  // a realized block goes where the human drew it
  layer_.draw(f.m, f.underlay);
}

// Group → enter, leaf → code (14.3).
void Canvas::Impl::take_double_click(Frame& f) {
  ed::NodeId node;
  if (!f.locked) {
    node = ed::GetDoubleClickedNode();
  } else if (hovered_ && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    node = ed::GetHoveredNode();  // locked, the editor does not see double clicks on blocks: they come with its drag button
  }
  if (!node) return;
  if (auto sketched = layer_.drawn.nodes.find(node.Get()); sketched != layer_.drawn.nodes.end()) {
    if (!f.locked) layer_.edit(sketched->second);
    return;
  }
  auto drawn = f.pins.blocks.find(node.Get());
  if (drawn == f.pins.blocks.end() || ImGui::GetIO().KeyShift) return;
  const auto* b = f.snap.block(drawn->second);
  const auto* box = f.m.box(b->id);
  if (b->kind == "group" || (box != nullptr && !box->closed)) {
    f.go_into = b->id;
    return;
  }
  s_.select(b->id);
  if (box != nullptr) return;  // the code of others
  if (s_.notes) {
    book_.open(f.m, b->id);  // a note opens its text (ADR 0038)
  } else {
    s_.req.open_file.clear();
  }
}

// A selection made elsewhere (the tree, the search, a level entered, a click on the empty place) becomes the canvas's too: the
// block still selected on the canvas would take it back otherwise.
void Canvas::Impl::follow_selection(const Frame& f) {
  if (s_.req.selected != selected_) {
    ed::ClearSelection();
    for (const auto& [nid, id] : f.pins.blocks) {
      if (id == s_.req.selected) {
        ed::SelectNode(ed::NodeId(nid));
        break;
      }
    }
    selected_ = s_.req.selected;
  }
  ed::NodeId chosen[8];
  if (ed::GetSelectedNodes(chosen, 8) != 1) return;
  auto it = f.pins.blocks.find(chosen[0].Get());
  if (it == f.pins.blocks.end() || s_.req.selected == it->second || ImGui::IsMouseDragging(0)) return;
  s_.select(it->second);
  selected_ = it->second;
}

void Canvas::Impl::show_tips(const Frame& f) {
  const bool menu_open = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
  auto show = [&](const std::string& text) {
    if (!menu_open && !text.empty()) ImGui::SetTooltip("%s", text.c_str());
  };
  if (const auto* line = lines_.find(ed::GetHoveredLink().Get())) show(Lines::bundle_text(*line));
  if (!lines_.tip().empty()) {
    show(lines_.tip());
  } else if (lines_.own_under_mouse()) {
    show(Lines::bundle_text(*lines_.under_mouse()));
  }
  cards_.hover_pin = 0;
  const auto pin = ed::GetHoveredPin().Get();
  if (pin == 0) return;
  if (auto it = f.pins.names.find(pin); it != f.pins.names.end()) {
    cards_.hover_pin = pin;
    const auto parts = base::split(it->second, ':', false);  // what the point is
    if (parts.size() != 3 || ImGui::IsMouseDragging(0) || f.pins.cards.contains(parts[0])) return;
    if (parts[2] == "fn") {
      show(fmt::format(fmt::runtime(tr("Function {}()")), parts[1]));
    } else if (parts[1].empty()) {
      show(parts[2] == "in" ? tr("Who uses it") : tr("What it uses"));
    }
  } else if (auto port = layer_.drawn.pin_port.find(pin); port != layer_.drawn.pin_port.end() && !ImGui::IsMouseDragging(0)) {
    // A function or port of a sketch block: the whole line, with its type.
    const auto* b = design_.sketch.find(layer_.drawn.pin_of[pin]);
    if (b == nullptr) return;
    for (const auto& p : b->ports) {
      if (p.dir + " " + p.name == port->second) show(agents::port_line(p));
    }
  }
}

// A line (or its bend over a block) under the mouse: no block takes the focus.
std::string Canvas::Impl::unit_under_mouse(const Frame& f) const {
  if (lines_.under_mouse() != nullptr) return {};
  if (auto it = f.pins.blocks.find(ed::GetHoveredNode().Get()); it != f.pins.blocks.end()) return it->second;
  if (const auto name = f.pins.name(ed::GetHoveredPin().Get()); !name.empty()) return base::split(name, ':', false).front();
  return {};
}

// A level that is opened, or opened in place, is fitted before it is drawn, from where the model puts its blocks and how big it says they are:
// no frame shows it out of its place (docs/adr/0101). fit_if_asked looks again when they were drawn.
void Canvas::Impl::fit_level(const Frame& f) {
  const auto view = view_name(f.m);
  const bool entered = fitted_view_ != view;
  if (!entered && !(s_.ask.fit_next && s_.shown.layout != f.m.layout_key)) return;
  fitted_view_ = view;
  if (entered) s_.ask.fit_frames = 3;
  ImVec2 a(FLT_MAX, FLT_MAX);
  ImVec2 b(-FLT_MAX, -FLT_MAX);
  for (const auto& n : f.m.graph.nodes) {
    const auto at = f.m.level.pos.find(n.id);
    if (at == f.m.level.pos.end()) continue;
    const ImVec2 p(static_cast<float>(at->second.x), static_cast<float>(at->second.y));
    const auto [w, h] = layout_.size(f.m, n.id);
    a = ImVec2(std::min(a.x, p.x), std::min(a.y, p.y));
    b = ImVec2(std::max(b.x, p.x + w), std::max(b.y, p.y + h));
  }
  if (a.x >= b.x) return;
  const auto& free = s_.room.free;
  const float text = theme::text_scale();
  fit_canvas(editor_.get(), a, b, min_, max_, ImVec2(free.min.x, free.min.y + s_.room.chrome_h), free.max, 1.5f * text);
  text_zoom_.fitted(text);
  if (f.scope == s_.req.scope) profile_.shown(view);
}

// When a level is opened, not after every move or resize; into the part of the canvas below the toolbar that no panel covers.
void Canvas::Impl::fit_if_asked() {
  const float text = theme::text_scale();
  text_zoom_.follow(editor_.get(), text);
  if (s_.ask.fit_frames <= 0 || --s_.ask.fit_frames > 0) return;
  const auto& free = s_.room.free;
  fit_canvas(editor_.get(), min_, max_, ImVec2(free.min.x, free.min.y + s_.room.chrome_h), free.max, 1.5f * text);
  text_zoom_.fitted(text);
}

// A hand over what can be clicked or dragged into a link, the move arrows while a block or the canvas is dragged.
void Canvas::Impl::set_cursor(const Frame& f) {
  const bool pans = ImGui::IsMouseDragging(1) || ImGui::IsMouseDragging(2);
  if (!hovered_ && !pans && !ImGui::IsMouseDragging(0)) return;
  if (ImGui::IsMouseClicked(0)) {
    drag_from_node_ = !f.locked && !hover_unit_.empty() && !ed::GetHoveredPin();
    locked_press_ = f.locked && !hover_unit_.empty();
  }
  if (ImGui::IsMouseReleased(0)) drag_from_node_ = locked_press_ = false;
  if (pans || (ImGui::IsMouseDragging(0) && drag_from_node_ && !layout_.resizing())) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
  } else if (ed::GetHoveredPin() || ed::GetHoveredLink()) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  }
}

// The highlight is cleared only by a plain left click on the background. The editor reports
// a background "click" on the release of any button, also after a drag, and only in End():
// panning with the right button or drawing a selection rectangle must keep the highlight.
void Canvas::Impl::take_background_click(const Frame& f) {
  if (f.locked && locked_press_ && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {  // a block or a point dragged in vain
    ImGui::SetMouseCursor(ImGuiMouseCursor_NotAllowed);
    ImGui::SetTooltip("%s", with_icon(Icon::Lock, tr("The schema is locked")).c_str());
  }
  const auto& io = ImGui::GetIO();
  const bool dragged = io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] >= io.MouseDragThreshold * io.MouseDragThreshold;
  if (ed::GetBackgroundClickButtonIndex() != ImGuiMouseButton_Left || dragged || io.KeyShift || !f.header_hit.empty()) return;
  s_.lit.pinned.clear();
  // It selects the block the empty place lies in: an opened group around it, else the group whose level this is, at the top
  // the whole project.
  s_.select(f.frame_under.empty() ? f.scope : f.frame_under);
}

// Ctrl+Shift+click selects a block, or an opened group by its title row, until Esc (docs/adr/0072). Shift+click keeps a
// block's links lit (again: off); Shift+double-click opens a group in place. A click on a frame's path closes that group.
void Canvas::Impl::take_clicks(const Frame& f) {
  const auto& io = ImGui::GetIO();
  std::string open;
  if (io.KeyShift && ImGui::IsMouseClicked(0) && !layout_.resizing()) {
    if (io.KeyCtrl) {
      if (hovered_) s_.pick(!hover_unit_.empty() ? hover_unit_ : !f.header_hit.empty() ? f.header_hit : f.header_frame);
    } else if (!hover_unit_.empty()) {
      if (!s_.lit.pinned.erase(hover_unit_)) s_.lit.pinned.insert(hover_unit_);
      if (ImGui::IsMouseDoubleClicked(0)) open = hover_unit_;
    }
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Escape) && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) s_.lit.pinned.clear();
  if (!open.empty()) open_in_place(f, open);
  if (!f.header_hit.empty() && ImGui::IsMouseClicked(0) && !io.KeyShift) close_in_place(f, f.header_hit);
}

// With everything inside it.
void Canvas::Impl::open_in_place(const Frame& f, const std::string& group) {
  const auto* g = f.snap.block(group);
  if (g == nullptr || g->kind != "group" || g->children.empty()) return;
  std::set<std::string> open(s_.req.expanded.begin(), s_.req.expanded.end());
  open.insert(g->id);
  for (const auto& b : f.snap.blocks) {
    if (b.kind == "group" && b.id.starts_with(g->id + ".")) open.insert(b.id);
  }
  s_.req.expanded.assign(open.begin(), open.end());
  s_.lit.pinned.erase(g->id);
  s_.ask.fit_next = true;
}

// And what is inside.
void Canvas::Impl::close_in_place(const Frame& f, const std::string& group) {
  auto& expanded = s_.req.expanded;
  if (std::exchange(s_.req.all_levels, false)) {
    // "All levels" is every group opened; closing one turns it into an explicit list.
    expanded.clear();
    for (const auto& b : f.snap.blocks) {
      if (b.kind == "group" && (f.scope.empty() || b.id.starts_with(f.scope + "."))) expanded.push_back(b.id);
    }
    std::sort(expanded.begin(), expanded.end());
  }
  std::erase_if(expanded, [&](const std::string& id) { return id == group || id.starts_with(group + "."); });
  s_.ask.fit_next = true;
}

// Manual moves and sizes are saved and win over the automatic layout (14.2).
void Canvas::Impl::change_layout(const Frame& f) {
  layout_.save_changes(f.m, f.pins.blocks, f.nested);
  dropping_.save(f);
  if (f.reset_one) layout_.save(f.m, false, s_.dialog.target);
  if (std::exchange(s_.ask.arrange, false)) arrange_.run(f, plan_);
  if (f.auto_layout) layout_.reset(f.m);
}

// An empty level: a button for its first block (or note). A box of uncut code has no blocks inside but folders (docs/adr/0124).
void Canvas::Impl::draw_empty(const Model& m) {
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float fs = ImGui::GetFontSize();
  if (const auto* box = m.box(m.req.scope)) {
    draw_folder_map(*box, {ImVec2(p.x + fs * 0.6f, p.y + fs * 0.6f), ImVec2(p.x + avail.x - fs * 0.6f, p.y + avail.y - fs * 0.6f)});
    return;
  }
  dropping_.take_empty(p, ImVec2(p.x + avail.x, p.y + avail.y));
  const char* text = s_.notes ? tr("No notes in this topic yet.") : tr("No blocks on this level.");
  const std::string button = with_icon(Icon::Plus, s_.notes ? tr("New note") : tr("Add block"));
  const float y = p.y + avail.y * 0.36f;
  ImFont* big = theme::icon_font_big();
  const float size = big->FontSize * 1.6f;
  ImGui::GetWindowDrawList()->AddText(big, size, ImVec2(p.x + (avail.x - size) * 0.5f, y), ImGui::GetColorU32(theme::col(theme::kTextFaint)), icon(s_.notes ? Icon::Files : Icon::Cube));
  ImGui::SetCursorScreenPos(ImVec2(p.x + (avail.x - ImGui::CalcTextSize(text).x) * 0.5f, y + size + fs * 0.6f));
  ui::muted("%s", text);
  const float bw = ImGui::CalcTextSize(button.c_str()).x + fs * 2;
  ImGui::SetCursorScreenPos(ImVec2(p.x + (avail.x - bw) * 0.5f, ImGui::GetCursorScreenPos().y + fs * 0.4f));
  if (!ui::primary_button(button, ImVec2(bw, 0))) return;
  if (s_.notes) {
    s_.note_dialog.open = "add_note";
    s_.note_dialog.target = s_.req.scope;
    s_.note_dialog.title.clear();
    s_.note_dialog.focus = true;
  } else {
    s_.dialog.open = "add_block";
    s_.dialog.target = s_.req.scope;
  }
}

void Canvas::Impl::set_all_levels(bool on) {
  s_.req.all_levels = on;
  s_.req.expanded.clear();
  s_.ask.fit_next = true;
}

void Canvas::Impl::square_lines(bool on) {
  if (s_.settings.square_lines == on) return;
  s_.settings.square_lines = on;
  bends_.changed();
  s_.settings_changed();
}

void Canvas::Impl::set_locked(bool on) {
  if (s_.settings.schema_locked == on) return;
  s_.settings.schema_locked = on;
  if (on) {
    design_.set(false);  // the sketch is kept; it is drawn again when freed and turned on
    lines_.drop_bend();
  }
  s_.settings_changed();
}

// --- the canvas ----------------------------------------------------------------------------------

Canvas::Canvas(State& s, NoteBook& book, Marks& marks, Design& design, SketchLayer& layer)
    : impl_(std::make_unique<Impl>(*this, s, book, marks, design, layer)) {}

Canvas::~Canvas() = default;

void Canvas::begin_frame(const Model& m) { impl_->begin_frame(m); }
void Canvas::draw(const Model& m) { impl_->draw(m); }
void Canvas::draw_empty(const Model& m) { impl_->draw_empty(m); }
void Canvas::set_all_levels(const Model& m, bool on) {
  (void)m;
  impl_->set_all_levels(on);
}
bool Canvas::hovered() const { return impl_->hovered(); }
void Canvas::arrange_buttons(const Model& m) { impl_->arrange_buttons(m); }
void Canvas::square_lines(bool on) { impl_->square_lines(on); }
void Canvas::set_locked(bool on) { impl_->set_locked(on); }

}  // namespace kk::gui
