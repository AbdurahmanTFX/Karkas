#include "block_card.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_node_editor.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/marks.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/project/schema.hpp"
#include "manual_layout.hpp"
#include "node_text.hpp"
#include "sockets.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

namespace {

// Level of detail (ADR 0023): when the block's text would be smaller than this on screen (a zoomed out schema, "All levels"),
// the block is a card with only its name, as large as the block allows; zooming in brings the inside back. The pins keep
// their places, so the lines do not move when a block switches.
constexpr float kOverviewTextPx = 8.0f;  // line height on screen; letters are about half of it

// Text at an absolute position (inside a node), clipped to `width`.
void text_at(float x, float y, const std::string& s, float width, bool disabled = false) {
  auto t = fit(s, width);
  if (t.empty()) return;
  ImGui::SetCursorScreenPos(ImVec2(x, y));
  if (disabled) {
    ImGui::TextDisabled("%s", t.c_str());
  } else {
    ImGui::TextUnformatted(t.c_str());
  }
}

// One block in one frame: a real one, or a ghost of the change.
class BlockCard {
 public:
  BlockCard(BlockCards& cards, Frame& f, std::string unit, const analysis::BlockRow* row, const GhostBlock* ghost)
      : c_(cards), s_(cards.s), f_(f), unit_(std::move(unit)), nid_(hid("node:" + unit_)), row_(row), ghost_(ghost) {
    read();
    measure();
    choose_colors();
  }

  void draw() {
    if (row_ != nullptr) f_.pins.blocks[nid_] = unit_;
    begin();
    if (!overview_) draw_title();
    draw_points();
    y_ += lh_ + ImGui::GetStyle().ItemSpacing.y * 0.5f;
    if (s_.notes && row_ != nullptr && !overview_) {
      draw_note();
    } else if (y_ + lh_ <= o_.y + inner_h_) {
      if (!overview_) draw_purpose();
      y_ += lh_;  // the line keeps its place: ports do not move with the zoom
    }
    if (kind_ != "group") draw_ports();
    if (overview_) draw_big_name();
    end();
    draw_behind();
  }

 private:
  void read() {
    kind_ = row_ != nullptr ? row_->kind : ghost_->kind;
    purpose_ = row_ != nullptr ? row_->purpose : ghost_->purpose;
    status_ = row_ != nullptr ? row_->status : "design";
    name_ = project::last_segment(row_ != nullptr ? row_->id : ghost_->id);
    box_ = f_.m.box(unit_);
    if (box_ != nullptr) {  // nobody has read the lines of others
      purpose_ = box_->closed ? tr("of others") + std::string(", ") + fmt::format(fmt::runtime(tr("files: {}")), box_->files) : fmt::format(fmt::runtime(tr("files: {}, lines: {}")), box_->files, box_->lines);
    }
    if (s_.notes && !purpose_.empty()) name_ = purpose_;  // a note or topic is called by its title (ADR 0038)
    if (ghost_ != nullptr) name_ = "+ " + name_;
    dim_ = f_.lit.dimming && !f_.lit.lit.contains(unit_) && ghost_ == nullptr;
    active_ = row_ != nullptr && s_.lit.active.contains(unit_);
  }

  // Size of the block and the font scale that makes its text fit (text follows size).
  void measure() {
    ManualLayout::Size base;
    if (row_ != nullptr) {
      size_ = c_.layout.size(f_.m, unit_);
      base = c_.layout.base_size(f_.m, unit_);
    } else {
      const Box& b = f_.places.at(unit_);
      size_ = base = {b.b.x - b.a.x, b.b.y - b.a.y};
    }
    font_ = std::clamp(std::min(size_.first / base.first, size_.second / base.second), 0.55f, 2.5f);
    inner_w_ = size_.first - 2 * kPadX;
    inner_h_ = size_.second - 2 * kPadY;
  }

  // The same card for every block; its own color only touches it (the icon, the points and the edge carry it).
  void choose_colors() {
    tint_ = ghost_ != nullptr ? theme::col(theme::kGreen) : s_.settings.blocks_by_block ? s_.color_of(f_.m, unit_) : status_color(status_);
    if (box_ != nullptr) tint_ = theme::col(theme::kTextMuted);  // uncut code is grey, whatever is inside (docs/adr/0124)
    const ImU32 tint = ImGui::ColorConvertFloat4ToU32(with_alpha(tint_, 1.0f));
    fill_ = theme::col(theme::mix(theme::kCardBg, tint, box_ != nullptr ? 0.16f : 0.05f), ghost_ != nullptr ? 0.55f : 1.0f);
    edge(theme::col(theme::mix(theme::kBorderStrong, tint, 0.35f)), 1.0f);
    if (status_ == "failing" || status_ == "drift") edge(status_color(status_), 2.5f);
    if (status_ == "needs_review") edge(theme::col(theme::kOrange), 3.0f);
    if (row_ != nullptr && s_.lit.missing.contains(unit_)) edge(theme::col(theme::kRed), 2.5f);  // the last check names it (docs/adr/0123)
    if (active_) edge(theme::col(theme::kYellow, static_cast<float>(0.6 + 0.4 * std::sin(s_.pulse * 5.0))), 3.0f);
    if (row_ != nullptr && s_.is_picked(unit_)) {
      edge(theme::col(theme::kAccentSoft), 3.0f);
      fill_ = theme::col(theme::mix(theme::kCardBg, theme::kAccent, 0.22f));
    } else if (row_ != nullptr && row_->kind == "group" && f_.lit.picked.contains(unit_)) {  // a selected block is inside
      edge(theme::col(theme::kAccentSoft, 0.65f), 2.5f);
    } else if (s_.lit.pinned.contains(unit_)) {
      edge(theme::col(theme::kYellow), 3.0f);
    } else if (f_.lit.dimming && f_.lit.focus.contains(unit_)) {
      edge(theme::col(theme::kLift, 0.9f), 2.5f);
    }
    // The block chosen in the tree or here: its edge and a soft light around it glide in (ADR 0071).
    chosen_ = anim::on(static_cast<ImGuiID>(nid_), row_ != nullptr && s_.req.selected == unit_, 0.18f);
    if (chosen_ > 0.01f && edge_w_ < 2.5f) {
      edge(theme::col(theme::mix(ImGui::ColorConvertFloat4ToU32(edge_), theme::kAccentSoft, chosen_)), 1.0f + 0.6f * chosen_);
    }
    if (dim_) {
      fill_.w = f_.lit.soft ? 0.6f : 0.35f;
      edge_.w = f_.lit.soft ? 0.4f : 0.15f;
    }
    const auto& touched = f_.m.ghost.touched;
    dashed_ = ghost_ != nullptr || (f_.ghost.on && std::find(touched.begin(), touched.end(), unit_) != touched.end());
    if (dashed_) edge_.w = 0.0f;  // drawn dashed behind it
  }

  void edge(ImVec4 color, float width) {
    edge_ = color;
    edge_w_ = width;
  }

  // The strength of a mark: `full`, less when the block is dimmed.
  [[nodiscard]] float faded(float full) const { return dim_ ? (f_.lit.soft ? 0.55f : 0.3f) : full; }

  void begin() {
    ed::PushStyleColor(ed::StyleColor_NodeBg, fill_);
    ed::PushStyleColor(ed::StyleColor_NodeBorder, edge_);
    ed::PushStyleVar(ed::StyleVar_NodeBorderWidth, edge_w_);
    ed::PushStyleVar(ed::StyleVar_NodePadding, ImVec4(kPadX, kPadY, kPadX, kPadY));
    if (ghost_ != nullptr) ed::SetNodePosition(nid_, f_.places.at(unit_).a);
    ed::BeginNode(nid_);
    ImVec4 text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    ImVec4 weak = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    if (dim_) {
      text.w = f_.lit.soft ? 0.55f : 0.25f;
      weak.w = f_.lit.soft ? 0.4f : 0.18f;
    }
    if (ghost_ != nullptr) text = theme::col(theme::kGreen);
    ImGui::PushStyleColor(ImGuiCol_Text, text);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, weak);
    // Text, line spacing and gaps all follow the block size.
    ImGui::SetWindowFontScale(font_);
    const ImVec2 spacing = ImGui::GetStyle().ItemSpacing;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(spacing.x * font_, spacing.y * font_));
    o_ = ImGui::GetCursorScreenPos();
    y_ = o_.y;
    lh_ = ImGui::GetTextLineHeightWithSpacing();
    text_h_ = ImGui::GetTextLineHeight();
    sock_r_ = std::max(3.0f, text_h_ * 0.24f);
    overview_ = text_h_ * ed::GetCurrentZoom() < kOverviewTextPx;
    if (overview_) f_.pins.cards.insert(unit_);
  }

  // Line 1 (on a band of the block's color): kind icon, name, status dot on the right.
  void draw_title() {
    const Icon kind = box_ != nullptr ? (box_->closed ? Icon::Lock : Icon::Archive) : kind_ == "group" ? Icon::Folder : kind_ == "entry" ? Icon::Play : kind_ == "shared" ? Icon::Library : s_.notes ? Icon::File : Icon::Cube;
    const float dot_w = ImGui::CalcTextSize(icon(Icon::Dot)).x;
    const float icon_w = ImGui::CalcTextSize(icon(kind)).x + ImGui::GetStyle().ItemSpacing.x * 0.6f;
    const float x = o_.x + sock_r_ * 0.8f;
    mark(x, theme::col(theme::kLift), 0.9f, icon(kind));
    text_at(x + icon_w, y_, name_, inner_w_ - icon_w - dot_w - sock_r_ * 2.5f);
    if (s_.notes) return;  // notes have no status
    const bool touched = row_ != nullptr && s_.lit.touched.contains(unit_);
    mark(o_.x + inner_w_ - dot_w - sock_r_ * 0.8f, active_ || touched ? theme::col(theme::kYellow) : status_color(status_), 1.0f, icon(Icon::Dot));
    float left = o_.x + inner_w_ - dot_w - sock_r_ * 1.2f;  // the marks go left of the dot
    if (c_.marks.pins(unit_) > 0) {                         // a pinned block (docs/adr/0059)
      left -= ImGui::CalcTextSize(icon(Icon::Pin)).x;
      mark(left, theme::col(theme::kYellow), 1.0f, icon(Icon::Pin));
    }
    if (auto owner = c_.marks.owner_of(unit_); !owner.empty()) {  // the member it is assigned to (docs/adr/0065): their initial
      const std::string initial(1, static_cast<char>(std::toupper(static_cast<unsigned char>(owner[0]))));
      left -= ImGui::CalcTextSize(initial.c_str()).x + 4;
      mark(left, theme::col(theme::kAccentSoft), 1.0f, initial.c_str());
    }
    if (c_.marks.remarks(unit_) > 0) {  // open remarks or pending requests for the owner (docs/adr/0064)
      left -= ImGui::CalcTextSize(icon(Icon::Chat)).x + 2;
      mark(left, theme::col(theme::kAccentSoft), 1.0f, icon(Icon::Chat));
    }
  }

  void mark(float x, ImVec4 color, float strength, const char* text) {
    ImGui::SetCursorScreenPos(ImVec2(x, y_));
    ImGui::TextColored(with_alpha(color, faded(strength)), "%s", text);
  }

  // The block's own in/out points: one per side its lines use.
  void draw_points() {
    if (kind_ != "entry" || c_.plan.has_in(unit_)) draw_points(true, c_.plan.in_points(unit_));
    if (kind_ != "shared" || c_.plan.has_out(unit_)) draw_points(false, c_.plan.out_points(unit_));
  }
  void draw_points(bool input, const LinePlan::Sides& sides) {
    if (sides.empty()) draw_point(input, input ? 'L' : 'R', {});
    for (const auto& [side, kinds] : sides) draw_point(input, side, kinds);
  }
  void draw_point(bool input, char side, const std::set<std::string>& kinds) {
    // In on the left and out on the right stay on the title line; a point moved to the other side sits one line lower.
    // Top/bottom: in at 35 %, out at 65 % of the width.
    const bool natural = side == (input ? 'L' : 'R');
    const float title_y = o_.y + text_h_ * 0.5f + (natural ? 0.0f : lh_);
    const float across = o_.x + inner_w_ * (input ? 0.35f : 0.65f);
    ImVec2 c;
    switch (side) {
      case 'L': c = ImVec2(left_x(), title_y); break;
      case 'R': c = ImVec2(right_x(), title_y); break;
      case 'T': c = ImVec2(across, o_.y - kPadY); break;
      default: c = ImVec2(across, o_.y + inner_h_ + kPadY); break;
    }
    auto shape = SocketShape::Arrow;
    if (!kinds.empty() && !kinds.contains("call") && !kinds.contains("data") && !kinds.contains("event")) {
      shape = kinds.contains("state") ? SocketShape::State : SocketShape::Use;
    }
    const auto pid = hid(point_key(unit_, input, side));
    const float r = sock_r_ * 2.2f;
    make_pin(pid, input, c, side, ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), unit_ + "::" + (input ? "in" : "out"));
    draw_socket_at(pid, c, side, {.shape = shape, .color = input ? in_color() : own_color(), .used = !kinds.empty(), .input = input});
  }

  // A pin of the node editor at socket `c`; `side` gives the direction its lines leave in.
  void make_pin(std::uintptr_t pid, bool input, ImVec2 c, char side, ImVec2 a, ImVec2 b, std::string name) {
    const ImVec2 d = side_dir(side);
    ed::PushStyleVar(input ? ed::StyleVar_TargetDirection : ed::StyleVar_SourceDirection, d);
    ed::BeginPin(pid, input ? ed::PinKind::Input : ed::PinKind::Output);
    ed::PinRect(a, b);
    ed::PinPivotRect(c, c);
    ed::EndPin();
    ed::PopStyleVar();
    f_.pins.shown.insert(pid);
    f_.pins.sockets[pid] = Socket{c, d};
    f_.pins.names[pid] = std::move(name);
  }

  void draw_socket_at(std::uintptr_t pid, ImVec2 c, char side, SocketLook look) {
    if (overview_) return;  // a card shows its name only
    look.radius = pid == c_.hover_pin ? sock_r_ * 1.45f : sock_r_;
    look.dim = dim_;
    draw_socket(ImGui::GetWindowDrawList(), c, side, look);
  }

  // A note shows the first lines of its text, a topic how many notes it holds (ADR 0038).
  void draw_note() {
    const float x = o_.x + sock_r_ * 0.6f;
    const float w = inner_w_ - sock_r_ * 1.2f;
    if (kind_ == "group") {
      if (y_ + lh_ <= o_.y + inner_h_) text_at(x, y_, fmt::format(fmt::runtime(tr("notes: {}")), row_->children.size()), w);
      return;
    }
    const auto* n = c_.book.of(f_.m, unit_);
    // Its first lines, a Markdown note's without their marks (worked out by the worker, ADR 0040).
    std::vector<std::string> lines = n != nullptr ? n->preview : std::vector<std::string>{};
    if (lines.empty()) lines.emplace_back(tr("(empty)"));
    for (const auto& l : lines) {
      if (y_ + lh_ > o_.y + inner_h_) break;
      text_at(x, y_, l, w, true);
      y_ += lh_;
    }
  }

  void draw_purpose() {
    std::string text = purpose_;
    if (kind_ == "group" && row_ != nullptr) text += fmt::format(" ({})", row_->children.size());
    text_at(o_.x + sock_r_ * 0.6f, y_, text, inner_w_ - sock_r_ * 1.2f);
  }

  // Ports in two columns by the side their lines go to. Ports that do not fit fold into "+N" points; lines to them attach there.
  void draw_ports() {
    auto& columns = c_.plan.columns(unit_);
    if (columns.first.empty() && columns.second.empty()) fill_columns(columns);
    const auto& [left, right] = columns;
    const int rows = std::max(1, static_cast<int>((o_.y + inner_h_ - y_) / lh_));
    const auto need = std::max(left.size(), right.size());
    const auto shown = need <= static_cast<std::size_t>(rows) ? need : static_cast<std::size_t>(rows - 1);
    for (std::size_t i = 0; i < shown; ++i) {
      const float y = y_ + static_cast<float>(i) * lh_;
      if (i < left.size()) draw_port(left[i], y, 'L', left[i].dir != "out");
      if (i < right.size()) draw_port(right[i], y, 'R', right[i].dir != "out");
    }
    if (shown == need) return;
    const float y = y_ + static_cast<float>(shown) * lh_;
    draw_folded(left, shown, y, 'L');
    draw_folded(right, shown, y, 'R');
  }

  void fill_columns(LinePlan::Columns& columns) {
    std::set<std::string> removed;                              // "dir:name"
    std::vector<std::tuple<std::string, std::string, bool>> ports;  // dir, name, added
    if (row_ != nullptr) {
      for (const auto* p : c_.layout.ports_of(f_.m, unit_)) ports.emplace_back(p->dir, p->name, false);
      if (auto changed = f_.ghost.ports.find(unit_); changed != f_.ghost.ports.end()) {
        for (const auto* p : changed->second) {
          if (p->added) {
            ports.emplace_back(p->dir, p->name, true);
          } else {
            removed.insert(p->dir + ":" + p->name);
          }
        }
      }
    } else {
      for (const auto& p : ghost_->ports) ports.emplace_back(p.dir, p.name, true);
    }
    for (const auto& [dir, name, added] : ports) {
      PortLine r;
      r.pid = hid(pin_key(unit_, name, dir));
      r.label = dir == "fn" ? name + "()" : name;
      r.dir = dir;
      r.name = unit_ + ":" + name + ":" + dir;
      r.shape = dir == "fn" ? SocketShape::Square : c_.plan.event_port(unit_, name) ? SocketShape::Diamond : SocketShape::Circle;
      r.used = f_.units.port_used(unit_, name);
      r.added = added;
      r.removed = removed.contains(dir + ":" + name);
      (c_.plan.port_side(unit_, name, dir) == 'L' ? columns.first : columns.second).push_back(std::move(r));
    }
  }

  // A port row: label inside the block, socket on the left or right border.
  void draw_port(const PortLine& p, float y, char side, bool input) {
    const bool left = side == 'L';
    const ImVec2 c(left ? left_x() : right_x(), y + text_h_ * 0.5f);
    const ImVec4 text_color = p.added ? theme::col(theme::kGreen) : p.removed ? theme::col(theme::kRed) : ImGui::GetStyleColorVec4(ImGuiCol_Text);
    const float width = inner_w_ / 2 - sock_r_ * 1.5f;
    std::string text;
    float w = width * 0.6f;
    if (!overview_) {
      text = fit((p.added ? "+ " : "") + p.label, width);
      w = ImGui::CalcTextSize(text.c_str()).x;
    }
    const float x = left ? o_.x + sock_r_ * 0.9f : o_.x + inner_w_ - w - sock_r_ * 0.9f;
    if (!overview_) {
      ImGui::SetCursorScreenPos(ImVec2(x, y));
      ImGui::TextColored(text_color, "%s", text.c_str());
      if (p.removed) {
        ImGui::GetWindowDrawList()->AddLine(ImVec2(x, y + text_h_ * 0.55f), ImVec2(x + w, y + text_h_ * 0.55f), ImGui::GetColorU32(text_color), 1.5f);
      }
    }
    const ImVec2 a = left ? ImVec2(c.x - sock_r_ * 2, y) : ImVec2(x, y);
    const ImVec2 b = left ? ImVec2(x + w, y + text_h_) : ImVec2(c.x + sock_r_ * 2, y + text_h_);
    make_pin(p.pid, input, c, side, a, b, p.name);
    const ImVec4 color = p.added ? theme::col(theme::kGreen) : p.dir == "fn" ? theme::col(theme::kPurple) : p.dir == "out" ? own_color() : in_color();
    draw_socket_at(p.pid, c, side, {.shape = p.shape, .color = color, .used = p.used, .input = input});
  }

  // The "+N" point of the ports from `from` on.
  void draw_folded(const std::vector<PortLine>& ports, std::size_t from, float y, char side) {
    if (ports.size() <= from) return;
    const std::string dir = side == 'L' ? "in" : "out";
    PortLine p;
    p.pid = hid(pin_key(unit_, "+", dir));
    p.label = fmt::format("+{}", ports.size() - from);
    p.dir = dir;
    p.name = unit_ + ":+:" + dir;
    for (std::size_t i = from; i < ports.size(); ++i) {
      p.used = p.used || ports[i].used;
      f_.pins.folded[ports[i].pid] = p.pid;
    }
    draw_port(p, y, side, side == 'L');
  }

  // The card: the name alone, centered, as large as the block allows.
  void draw_big_name() {
    ImFont* font = theme::heading_font();  // medium weight: crisp when small
    const float base = font->FontSize;
    const ImVec2 one = font->CalcTextSizeA(base, FLT_MAX, 0.0f, name_.c_str());
    const float zoom = ed::GetCurrentZoom();
    float k = std::min(size_.first * 0.86f / std::max(1.0f, one.x), size_.second * 0.78f / std::max(1.0f, one.y));
    // ... but the names of one view about alike: no larger on screen than a title.
    k = std::max(std::min(k, 1.35f * theme::text_scale() * ImGui::GetFontSize() / (ImGui::GetCurrentWindow()->FontWindowScale * base * std::max(zoom, 0.05f))), 0.5f);
    // Shown larger than the small font was rasterized: the large one keeps it sharp.
    if (base * k * zoom > base * 1.3f) font = theme::display_font();
    const ImVec4 color = ghost_ != nullptr ? theme::col(theme::kGreen) : theme::col(theme::light() ? theme::kText : theme::kLift);
    ImGui::GetWindowDrawList()->AddText(font, base * k, ImVec2(o_.x + inner_w_ * 0.5f - one.x * k * 0.5f, o_.y + inner_h_ * 0.5f - one.y * k * 0.5f),
                                        ImGui::GetColorU32(with_alpha(color, faded(0.95f))), name_.c_str());
    if (row_ != nullptr && s_.lit.touched.contains(unit_)) {
      const float r = 3.5f * theme::text_scale() / std::max(zoom, 0.05f);
      ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(o_.x + inner_w_ - r, o_.y + r), r, ImGui::GetColorU32(theme::col(theme::kYellow, faded(1.0f))));
    }
  }

  void end() {
    // The block keeps exactly its size.
    ImGui::SetCursorScreenPos(o_);
    ImGui::Dummy(ImVec2(inner_w_, inner_h_));
    ImGui::PopStyleVar();
    ImGui::SetWindowFontScale(1.0f);
    if (!f_.nested && ghost_ == nullptr && !overview_ && !f_.locked) c_.layout.draw_grip(unit_, o_, inner_w_, inner_h_, size_);
    ImGui::PopStyleColor(2);
    ed::EndNode();
    ed::PopStyleVar(2);
    ed::PopStyleColor(2);
  }

  // The title band behind the first line, in the block's color (a card is the band over the whole block); the light around the
  // chosen one; a dashed border for the blocks of the selected change (new: green, edited: accent).
  void draw_behind() {
    auto* bg = ed::GetNodeBackgroundDrawList(nid_);
    if (bg == nullptr) return;
    const ImVec2 a = ed::GetNodePosition(nid_);
    const ImVec2 size = ed::GetNodeSize(nid_);
    const ImVec2 b(a.x + size.x, a.y + size.y);
    const float r = ed::GetStyle().NodeRounding;
    const float bottom = overview_ ? b.y - 1 : a.y + kPadY + lh_ + kPadY * 0.5f;
    bg->AddRectFilled(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, bottom), ImGui::GetColorU32(with_alpha(tint_, dim_ ? 0.05f : overview_ ? 0.16f : 0.13f)), r,
                      overview_ ? ImDrawFlags_RoundCornersAll : ImDrawFlags_RoundCornersTop);
    if (box_ != nullptr && box_->closed) draw_hatch(bg, a, b);
    if (chosen_ > 0.01f) ui::glow(bg, a, b, r, theme::kAccentSoft, faded(0.7f) * chosen_, 12.0f / std::max(0.2f, ed::GetCurrentZoom()));
    if (!dashed_) return;
    const ImU32 color = ImGui::GetColorU32(ghost_ != nullptr ? theme::col(theme::kGreen, 0.95f) : theme::col(theme::kAccentSoft));
    const ImVec2 p(a.x - 2, a.y - 2);
    const ImVec2 q(b.x + 2, b.y + 2);
    draw_dashes(bg, p, ImVec2(q.x, p.y), color);
    draw_dashes(bg, ImVec2(q.x, p.y), q, color);
    draw_dashes(bg, q, ImVec2(p.x, q.y), color);
    draw_dashes(bg, ImVec2(p.x, q.y), p, color);
  }

  // Slanted lines over the code of others: nobody opens it.
  void draw_hatch(ImDrawList* dl, ImVec2 a, ImVec2 b) const {
    const ImU32 color = ImGui::GetColorU32(theme::col(theme::kTextMuted, faded(0.16f)));
    const float w = b.x - a.x;
    const float h = b.y - a.y;
    for (float s = 12.0f; s < w + h; s += 12.0f) {
      dl->AddLine(ImVec2(a.x + std::min(s, w), a.y + std::max(0.0f, s - w)), ImVec2(a.x + std::max(0.0f, s - h), a.y + std::min(s, h)), color, 1.0f);
    }
  }

  void draw_dashes(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 color) const {
    const float len = std::hypot(b.x - a.x, b.y - a.y);
    if (len <= 0) return;
    const ImVec2 d((b.x - a.x) / len, (b.y - a.y) / len);
    for (float s = -static_cast<float>(std::fmod(s_.pulse * 18.0, 16.0)); s < len; s += 16.0f) {  // they run around the block
      const float from = std::max(0.0f, s);
      const float to = std::min(len, s + 9.0f);
      if (to > from) dl->AddLine(ImVec2(a.x + d.x * from, a.y + d.y * from), ImVec2(a.x + d.x * to, a.y + d.y * to), color, 2.0f);
    }
  }

  [[nodiscard]] float left_x() const { return o_.x - kPadX; }
  [[nodiscard]] float right_x() const { return o_.x + inner_w_ + kPadX; }
  [[nodiscard]] static ImVec4 in_color() { return theme::col(theme::kText); }
  [[nodiscard]] ImVec4 own_color() const { return with_alpha(tint_, 1.0f); }

  BlockCards& c_;
  State& s_;
  Frame& f_;
  const std::string unit_;
  const std::uintptr_t nid_;
  const analysis::BlockRow* row_;
  const GhostBlock* ghost_;
  const BoxView* box_ = nullptr;  // it is a box of uncut code

  std::string kind_, purpose_, status_, name_;
  bool dim_ = false, active_ = false, dashed_ = false;
  ManualLayout::Size size_;
  float font_ = 1, inner_w_ = 0, inner_h_ = 0;
  ImVec4 tint_, fill_, edge_;
  float edge_w_ = 1, chosen_ = 0;

  ImVec2 o_;  // where its text begins
  float y_ = 0, lh_ = 0, text_h_ = 0, sock_r_ = 0;
  bool overview_ = false;
};

}  // namespace

void BlockCards::draw(Frame& f) {
  for (const auto& n : f.m.graph.nodes) {
    if (const auto* row = f.snap.block(n.id)) BlockCard(*this, f, n.id, row, nullptr).draw();
  }
  for (const auto* g : f.ghost.blocks) BlockCard(*this, f, "ghost:" + g->id, nullptr, g).draw();
}

}  // namespace kk::gui
