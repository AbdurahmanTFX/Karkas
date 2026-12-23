#include "kk/gui/sketch_layer.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <imgui_node_editor.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/prototype.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/block_look.hpp"
#include "kk/gui/chat.hpp"
#include "kk/gui/dashes.hpp"
#include "kk/gui/design.hpp"
#include "kk/gui/dialog_fit.hpp"
#include "kk/gui/free_spot.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/layout/layout.hpp"
#include "kk/project/schema.hpp"
#include "node_text.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

namespace {

const theme::Ink kSketch{theme::kPurple};   // a block or dependency of the prototype

const theme::Ink kSketchKept{theme::kGreen};  // ... that the schema keeps

// A dashed curve from `a` (leaving to the right) to `b` (entering from the left), with an arrow.
void dashed_curve(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thick, bool dotted) {
  float dx = std::max(40.0f, std::fabs(b.x - a.x) * 0.5f);
  ImVec2 c1(a.x + dx, a.y);
  ImVec2 c2(b.x - dx, b.y);
  auto at = [&](float t) {
    float u = 1 - t;
    return ImVec2(u * u * u * a.x + 3 * u * u * t * c1.x + 3 * u * t * t * c2.x + t * t * t * b.x,
                  u * u * u * a.y + 3 * u * u * t * c1.y + 3 * u * t * t * c2.y + t * t * t * b.y);
  };
  // Sampled about every 3 units, then dashes of a fixed length along it: they no longer stretch with the distance.
  const float approx = std::hypot(c1.x - a.x, c1.y - a.y) + std::hypot(c2.x - c1.x, c2.y - c1.y) + std::hypot(b.x - c2.x, b.y - c2.y);
  const int seg = std::clamp(static_cast<int>(approx / 3.0f), 16, 4000);
  std::vector<ImVec2> pts;
  pts.reserve(static_cast<std::size_t>(seg) + 1);
  for (int k = 0; k <= seg; ++k) pts.push_back(at(static_cast<float>(k) / static_cast<float>(seg)));
  for (const auto& run : dash_runs(pts, dotted ? 2.5f : 9.0f, 6.0f)) {
    dl->AddPolyline(run.data(), static_cast<int>(run.size()), col, ImDrawFlags_None, thick);
  }
  ImVec2 t0 = at(0.96f);
  ImVec2 d(b.x - t0.x, b.y - t0.y);
  float len = std::max(0.001f, std::sqrt(d.x * d.x + d.y * d.y));
  d = ImVec2(d.x / len, d.y / len);
  ImVec2 n(-d.y, d.x);
  float s = 7.0f + thick;
  dl->AddTriangleFilled(b, ImVec2(b.x - d.x * s + n.x * s * 0.55f, b.y - d.y * s + n.y * s * 0.55f),
                        ImVec2(b.x - d.x * s - n.x * s * 0.55f, b.y - d.y * s - n.y * s * 0.55f), col);
}

const theme::Ink kSketchCol{theme::kPurple};

constexpr std::array<const char*, 5> kKinds = {"", "group", "leaf", "entry", "shared"};

constexpr std::array<const char*, 3> kDirs = {"fn", "in", "out"};  // the rows of the block dialog

int dir_index(const std::string& dir) { return dir == "in" ? 1 : dir == "out" ? 2 : 0; }

// What follows the direction in the row of the dialog: "update(dt: float) -> void", "frames Frame[]".
std::string row_text(const agents::SketchPort& p) { return agents::port_line(p).substr(p.dir.size() + 1); }

agents::SchemaShape snapshot_shape(const analysis::Snapshot& snap) {
  agents::SchemaShape s;
  std::set<std::string> parents;
  for (const auto& b : snap.blocks) {
    s.blocks.insert(b.id);
    if (!b.parent.empty()) parents.insert(b.parent);
    if (b.kind == "group") s.groups.insert(b.id);
  }
  for (const auto& g : s.groups) {
    if (!parents.contains(g)) s.childless_groups.insert(g);
  }
  for (const auto& l : snap.links) s.links.emplace_back(l.src_block, l.dst_block);
  for (const auto& p : snap.ports) s.ports[p.block].insert(p.dir + " " + p.name);
  return s;
}

}  // namespace

// --- prototype on the canvas (ADR 0035) ------------------------------------------------------

void SketchLayer::draw(const Model& m, int underlay_channel) {
  drawn.nodes.clear();
  drawn.pin_of.clear();
  drawn.pin_port.clear();
  socks_.clear();
  port_socks_.clear();
  const auto& snap = *m.snap;
  // What the schema keeps of the prototype, once it was given to the agents.
  agents::SketchCheck check;
  bool checked = !design_.sketch.sent.empty();
  if (checked) check = agents::check_sketch(design_.sketch, snapshot_shape(snap));
  float scale = std::max(0.6f, s_.settings.block_scale);
  float w = 230.0f * scale;
  for (const auto& sb : design_.sketch.blocks) {
    auto id = design_.sketch.id_of(sb);
    // A block the schema has now is drawn by the schema (at the place the human gave it).
    if (checked && !check.found[id].empty()) continue;
    auto nid = hid("sketch:" + id);
    drawn.nodes[nid] = id;
    if (!design_.placed.contains(id)) {
      ed::SetNodePosition(nid, ImVec2(sb.x, sb.y));
      design_.placed.insert(id);
    }
    ed::PushStyleColor(ed::StyleColor_NodeBg, with_alpha(kSketch, 0.14f));
    ed::PushStyleColor(ed::StyleColor_NodeBorder, ImVec4(0, 0, 0, 0));  // dashed, below
    ed::PushStyleVar(ed::StyleVar_NodePadding, ImVec4(12, 8, 12, 10));
    ed::BeginNode(nid);
    ImVec2 o = ImGui::GetCursorScreenPos();
    float inner = w - 24;
    float lh = ImGui::GetTextLineHeight();
    // Title: the sketch icon, the name, the kind.
    ImGui::PushStyleColor(ImGuiCol_Text, theme::mix(theme::kText, theme::kPurple, 0.25f));
    ImGui::TextUnformatted(with_icon(Icon::Sketch, sb.name).c_str());
    ImGui::PopStyleColor();
    if (!sb.kind.empty()) {
      ImGui::SameLine(0, 6);
      ImGui::TextColored(with_alpha(kSketch, 0.9f), "· %s", tr_kind(sb.kind));
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
    if (!sb.purpose.empty()) {
      ImGui::TextColored(theme::col(theme::kTextMuted), "%s", sb.purpose.c_str());
    } else {
      ImGui::TextDisabled("%s", tr("(the architect writes its purpose)"));
    }
    ImGui::PopTextWrapPos();
    if (checked) ImGui::TextColored(theme::col(theme::kRed), "%s", tr("not in the schema"));
    // Its functions and ports, as on a block of the schema: functions and inputs on the left, outputs on the right.
    struct Row {
      const agents::SketchPort* port;
      float y;
      bool left;
    };
    std::vector<Row> rows;
    {
      std::vector<const agents::SketchPort*> left, right;
      for (const auto& p : sb.ports) (p.dir == "out" ? right : left).push_back(&p);
      const std::size_t n = std::max(left.size(), right.size());
      if (n > 0) {
        ImGui::Dummy(ImVec2(inner, lh * 0.2f));
        const float y0 = ImGui::GetCursorScreenPos().y;
        const float half = inner * 0.5f - 4.0f;
        for (std::size_t i = 0; i < n; ++i) {
          const float y = y0 + static_cast<float>(i) * lh;
          for (const bool on_left : {true, false}) {
            const auto& col = on_left ? left : right;
            if (i >= col.size()) continue;
            const auto* p = col[i];
            const std::string label = fit(p->dir == "fn" ? p->name + "()" : p->name, half);
            const float tw = ImGui::CalcTextSize(label.c_str()).x;
            ImGui::SetCursorScreenPos(ImVec2(on_left ? o.x : o.x + inner - tw, y));
            ImGui::TextColored(p->dir == "fn" ? theme::col(theme::kPurple) : ImGui::GetStyleColorVec4(ImGuiCol_Text), "%s", label.c_str());
            rows.push_back({p, y + lh * 0.5f, on_left});
          }
        }
        ImGui::SetCursorScreenPos(ImVec2(o.x, y0 + static_cast<float>(n) * lh));
      }
    }
    ImGui::Dummy(ImVec2(inner, 1));
    // Pins: in on the left, out on the right of the title line; one more on each row.
    float cy = o.y + lh * 0.5f;
    ImVec2 in_c(o.x - 12, cy);
    ImVec2 out_c(o.x + inner + 12, cy);
    auto make_pin = [&](std::uintptr_t pid, ImVec2 c, bool input, bool square) {
      // A pin is an empty group of ImGui: at the top of the node it adds no height (each one below the content did).
      ImGui::SetCursorScreenPos(o);
      drawn.pin_of[pid] = id;
      ed::PushStyleVar(input ? ed::StyleVar_TargetDirection : ed::StyleVar_SourceDirection, ImVec2(input ? -1.0f : 1.0f, 0.0f));
      ed::BeginPin(pid, input ? ed::PinKind::Input : ed::PinKind::Output);
      ed::PinRect(ImVec2(c.x - 9, c.y - 9), ImVec2(c.x + 9, c.y + 9));
      ed::PinPivotRect(c, c);
      ed::EndPin();
      ed::PopStyleVar();
      auto* pdl = ImGui::GetWindowDrawList();
      if (square) {  // a function others call, as on a block of the schema
        pdl->AddRectFilled(ImVec2(c.x - 6, c.y - 6), ImVec2(c.x + 6, c.y + 6), theme::kEditorBg);
        pdl->AddRectFilled(ImVec2(c.x - 4.5f, c.y - 4.5f), ImVec2(c.x + 4.5f, c.y + 4.5f), ImGui::GetColorU32(kSketch));
      } else {
        pdl->AddCircleFilled(c, 5.0f, ImGui::GetColorU32(kSketch));
        pdl->AddCircle(c, 5.0f, theme::kEditorBg, 0, 1.5f);
      }
    };
    make_pin(hid("sketchpin:" + id + ":in"), in_c, true, false);
    make_pin(hid("sketchpin:" + id + ":out"), out_c, false, false);
    for (const auto& r : rows) {
      const std::string key = r.port->dir + " " + r.port->name;
      const ImVec2 c(r.left ? in_c.x : out_c.x, r.y);
      const auto pid = hid("sketchpin:" + id + ":" + key);
      make_pin(pid, c, r.left, r.port->dir == "fn");
      drawn.pin_port[pid] = key;
      port_socks_[id + "|" + key] = c;
    }
    socks_[id] = {in_c, out_c};
    ed::EndNode();
    ed::PopStyleVar();
    ed::PopStyleColor(2);
    // A dashed border: a block that is not there yet.
    if (auto* bg = ed::GetNodeBackgroundDrawList(nid)) {
      ImVec2 a = ed::GetNodePosition(nid);
      ImVec2 sz = ed::GetNodeSize(nid);
      ImVec2 b(a.x + sz.x, a.y + sz.y);
      ImU32 c = ImGui::GetColorU32(kSketch);
      // Around the block in one go: the dashes keep their length across the corners and on a side of any length.
      for (const auto& run : dash_runs({a, ImVec2(b.x, a.y), b, ImVec2(a.x, b.y), a}, 7.0f, 7.0f)) {
        bg->AddPolyline(run.data(), static_cast<int>(run.size()), c, ImDrawFlags_None, 2.0f);
      }
    }
    // The place the human gives it, kept when the drag ends.
    ImVec2 np = ed::GetNodePosition(nid);
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && (std::fabs(np.x - sb.x) > 0.5f || std::fabs(np.y - sb.y) > 0.5f)) {
      for (auto& b2 : design_.sketch.blocks) {
        if (design_.sketch.id_of(b2) == id) {
          b2.x = np.x;
          b2.y = np.y;
        }
      }
      design_.save();
    }
  }
  // Dependencies: dashed, from the out point of one block to the in point of the other; a real
  // block is reached at its border (or the border of the block that shows it on this level).
  std::set<std::string> shown;
  for (const auto& n : m.graph.nodes) shown.insert(n.id);
  auto end_point = [&](const std::string& id, bool out, const std::string& port) -> std::optional<ImVec2> {
    if (auto it = port_socks_.find(id + "|" + port); !port.empty() && it != port_socks_.end()) return it->second;
    if (auto it = socks_.find(id); it != socks_.end()) return out ? it->second.second : it->second.first;
    std::string target = id;
    if (checked) {
      if (auto f = check.found.find(id); f != check.found.end() && !f->second.empty()) target = f->second;
    }
    for (std::string x = target; !x.empty(); x = project::parent_id(x)) {
      if (!shown.contains(x)) continue;
      auto nid = hid("node:" + x);
      ImVec2 p = ed::GetNodePosition(nid);
      ImVec2 sz = ed::GetNodeSize(nid);
      if (sz.x <= 0) return std::nullopt;
      return ImVec2(out ? p.x + sz.x : p.x, p.y + std::min(sz.y * 0.5f, 22.0f));
    }
    return std::nullopt;
  };
  auto* dl = ImGui::GetWindowDrawList();
  int prev = dl->_Splitter._Current;
  dl->_Splitter.SetCurrentChannel(dl, underlay_channel);
  for (std::size_t i = 0; i < design_.sketch.links.size(); ++i) {
    const auto& l = design_.sketch.links[i];
    auto a = end_point(l.from, true, l.from_port);
    auto b = end_point(l.to, false, l.to_port);
    if (!a || !b) continue;
    int state = checked && i < check.links.size() ? check.links[i] : 0;
    ImVec4 col = checked && state == 1 ? kSketchKept : kSketch;
    dashed_curve(dl, *a, *b, ImGui::GetColorU32(with_alpha(col, 0.95f)), 2.5f, checked && state == -1);
  }
  dl->_Splitter.SetCurrentChannel(dl, prev);
  // "+ block" in the bar: the dialog opens with the block at the middle of the free part.
  if (s_.ask.sketch_block) {
    // Near the middle of the free part of the view, where it covers no block.
    s_.ask.sketch_block = false;
    ImVec2 c((s_.room.free.min.x + s_.room.free.max.x) * 0.5f, (s_.room.free.min.y + s_.room.free.max.y) * 0.5f);
    std::vector<CanvasBox> taken;
    auto take = [&](ed::NodeId nid) {
      const ImVec2 p = ed::GetNodePosition(nid);
      const ImVec2 sz = ed::GetNodeSize(nid);
      if (sz.x > 0) taken.push_back({p, ImVec2(p.x + sz.x, p.y + sz.y)});
    };
    for (const auto& n : m.graph.nodes) take(hid("node:" + n.id));
    for (const auto& [nid, sid] : drawn.nodes) take(nid);
    const CanvasBox view{ed::ScreenToCanvas(ImVec2(s_.room.free.min.x, s_.room.free.min.y + s_.room.chrome_h)), ed::ScreenToCanvas(s_.room.free.max)};
    new_pos_ = free_spot(ed::ScreenToCanvas(c), ImVec2(w, 110.0f * scale), taken, view, 30.0f * scale);
    new_block(new_pos_);
  }
}

void SketchLayer::hide() {
  drawn.nodes.clear();
  drawn.pin_of.clear();
}

void SketchLayer::edit(const std::string& id) {
  target_ = id;
  dialog_ = true;
}

void SketchLayer::new_block(ImVec2 at) {
  new_pos_ = at;
  target_.clear();
  dialog_ = true;
}

void SketchLayer::new_link(std::uintptr_t a, std::uintptr_t b, const std::map<std::uintptr_t, std::string>& pin_of) {
  // The block of a pin: a sketch block, or the real block of a port or block point.
  auto owner = [&](std::uintptr_t p) -> std::string {
    if (auto it = drawn.pin_of.find(p); it != drawn.pin_of.end()) return it->second;
    if (auto it = pin_of.find(p); it != pin_of.end()) {
      auto parts = base::split(it->second, ':', false);
      return parts.empty() ? std::string() : parts[0];
    }
    return {};
  };
  // Which way the dependency goes, from the kinds of the two points, whichever was dragged first: a function is
  // called (its block is `to`), an in point or port receives (`to`), an out point or port uses or sends (`from`).
  auto role = [&](std::uintptr_t p) {
    if (auto it = drawn.pin_port.find(p); it != drawn.pin_port.end()) return it->second.starts_with("fn ") ? 2 : it->second.starts_with("in ") ? 1 : -1;
    if (auto it = drawn.pin_of.find(p); it != drawn.pin_of.end()) return hid("sketchpin:" + it->second + ":in") == p ? 1 : -1;
    if (auto it = pin_of.find(p); it != pin_of.end()) {
      if (it->second.ends_with(":fn")) return 2;
      if (it->second.ends_with(":in")) return 1;
      if (it->second.ends_with(":out")) return -1;
    }
    return 0;
  };
  // The function or port a point is ("fn update", "out level"); "" for the point of a block.
  auto port = [&](std::uintptr_t p) -> std::string {
    if (auto it = drawn.pin_port.find(p); it != drawn.pin_port.end()) return it->second;
    if (auto it = pin_of.find(p); it != pin_of.end()) {
      auto parts = base::split(it->second, ':', false);
      if (parts.size() == 3 && !parts[1].empty() && parts[1] != "+") return parts[2] + " " + parts[1];
    }
    return {};
  };
  const bool reverse = role(a) > role(b);
  std::string from = owner(a);
  std::string to = owner(b);
  std::string from_port = port(a);
  std::string to_port = port(b);
  if (reverse) {
    std::swap(from, to);
    std::swap(from_port, to_port);
  }
  bool dup = std::any_of(design_.sketch.links.begin(), design_.sketch.links.end(), [&](const agents::SketchLink& l) {
    return l.from == from && l.to == to && l.from_port == from_port && l.to_port == to_port;
  });
  bool ok = !from.empty() && !to.empty() && from != to && !dup;
  if (!ok) {
    ed::Suspend();
    ImGui::SetTooltip("%s", dup ? tr("This dependency is drawn already") : tr("These two points cannot be linked"));
    ed::Resume();
    ed::RejectNewItem(theme::col(theme::kRed), 2.0f);
    return;
  }
  if (ed::AcceptNewItem(kSketch, 3.0f)) {
    design_.remember();
    design_.sketch.links.push_back({from, to, "", from_port, to_port});
    design_.save();
  }
}

void SketchLayer::draw_bar(const Model& m) {
  if (!s_.design) return;
  // A sketch with nothing on it follows the level shown: design mode draws where the human is.
  if (design_.sketch.empty() && design_.sketch.scope != s_.req.scope) {
    design_.sketch.scope = s_.req.scope;
    design_.sketch.sent.clear();
    design_.sketch.map.clear();
    design_.msg.clear();
  }
  if (design_.sketch.scope != s_.req.scope) {
    ImGui::TextColored(kSketchCol, "%s", with_icon(Icon::Sketch, tr("Sketch")).c_str());
    ImGui::SameLine();
    ui::muted("%s", fmt::format(fmt::runtime(tr("drawn on {}")), design_.sketch.scope.empty() ? std::string("/") : design_.sketch.scope).c_str());
    ImGui::SameLine();
    if (ui::icon_button("pr_go", Icon::ArrowUp, tr("Open"))) s_.enter(design_.sketch.scope);
    return;
  }
  // The architect's run writes the sketch too (its renames, "sent"): read it again when it changed.
  if (ImGui::GetTime() - polled_ > 1.0) {
    polled_ = ImGui::GetTime();
    design_.reload();
  }
  place_realized(m);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(kSketchCol, "%s", with_icon(Icon::Sketch, tr("Sketch")).c_str());
  ImGui::SameLine(0, 10);
  // The idea: what is built (the architect reads it with the sketch).
  ImGui::SetNextItemWidth(std::max(160.0f, ImGui::GetContentRegionAvail().x * 0.42f));
  if (ImGui::InputTextWithHint("##idea", tr("Idea"), &design_.sketch.idea)) design_.save();
  // A block is added with the schema's own "+" (the toolbar, the menu of the canvas): in design mode it is the sketch's.
  const std::string send_label = with_icon(Icon::Check, design_.sketch.sent.empty() ? tr("Give to the architect") : tr("Send again"));
  ui::same_line_if_fits(ui::button_width(send_label.c_str()), 4);
  if (ui::primary_button(send_label, ImVec2(0, 0), ui::filled(theme::kPurple))) send(m);
  ui::same_line_if_fits(ui::icon_button_width(Icon::Trash, nullptr) + ui::icon_button_width(Icon::Close, nullptr) + 4, 4);
  if (ui::icon_button("pr_clear", Icon::Trash, tr("Clear the sketch"))) {
    design_.remember();
    (void)agents::clear_sketch(s_.root);
    design_.sketch = agents::Sketch{};
    design_.sketch.scope = s_.req.scope;
    design_.placed.clear();
    design_.positioned.clear();
    design_.msg.clear();
  }
  ImGui::SameLine(0, 4);
  if (ui::icon_button("pr_done", Icon::Close, tr("Close, the sketch stays"))) s_.design = false;
  // Counts and, once given to the agents, what the schema keeps.
  if (!design_.sketch.sent.empty()) {
    auto c = agents::check_sketch(design_.sketch, snapshot_shape(*m.snap));
    const std::string info = fmt::format(fmt::runtime(tr("kept: {}/{} blocks, {}/{} dependencies")), c.kept_blocks(), design_.sketch.blocks.size(),
                                c.kept_links(), design_.sketch.links.size());
    ui::muted("%s", info.c_str());
  }
  if (!design_.msg.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(theme::kOrange), "%s", design_.msg.c_str());
    ImGui::PopTextWrapPos();
  }
  // The dependencies, each removable (they are lines, not items of the canvas).
  if (!design_.sketch.links.empty()) {
    int remove = -1;
    for (std::size_t i = 0; i < design_.sketch.links.size(); ++i) {
      const auto& l = design_.sketch.links[i];
      // "app → saver.load()": an end at a function or port names it.
      auto end = [](const std::string& id, const std::string& port) {
        std::string out(project::last_segment(id));
        if (port.empty()) return out;
        const auto sp = port.find(' ');
        return out + "." + port.substr(sp + 1) + (port.starts_with("fn ") ? "()" : "");
      };
      std::string chip = fmt::format("{} → {}", end(l.from, l.from_port), end(l.to, l.to_port));
      if (i > 0) ImGui::SameLine(0, 4);
      if (ImGui::GetCursorPosX() + ImGui::CalcTextSize(chip.c_str()).x + 40 > ImGui::GetContentRegionMax().x) ImGui::NewLine();
      ImGui::PushID(static_cast<int>(i));
      ImGui::PushStyleColor(ImGuiCol_Button, with_alpha(kSketchCol, 0.18f));
      if (ImGui::SmallButton((chip + "  " + icon(Icon::Close)).c_str())) remove = static_cast<int>(i);
      ImGui::PopStyleColor();
      ImGui::SetItemTooltip("%s", tr("Remove"));
      ImGui::PopID();
    }
    if (remove >= 0) {
      design_.remember();
      design_.sketch.links.erase(design_.sketch.links.begin() + remove);
      design_.save();
    }
  }
}

void SketchLayer::remove(std::string id) {
  design_.remember();
  std::erase_if(design_.sketch.blocks, [&](const agents::SketchBlock& b) { return design_.sketch.id_of(b) == id; });
  std::erase_if(design_.sketch.links, [&](const agents::SketchLink& l) { return l.from == id || l.to == id; });
  design_.placed.erase(id);
  design_.save();
}

void SketchLayer::popups(const Model& m) {
  (void)m;
  if (ImGui::BeginPopup("sketch_menu")) {
    ImGui::TextDisabled("%s", target_.c_str());
    ImGui::Separator();
    if (ImGui::MenuItem(with_icon(Icon::Pencil, tr("Edit...")).c_str())) dialog_ = true;
    if (ImGui::MenuItem(with_icon(Icon::Plus, tr("Add function or port...")).c_str())) {
      dialog_ = true;
      sk_add_port_ = true;
    }
    if (ImGui::MenuItem(with_icon(Icon::Link, tr("Remove its dependencies")).c_str())) {
      design_.remember();
      std::erase_if(design_.sketch.links, [&](const agents::SketchLink& l) { return l.from == target_ || l.to == target_; });
      design_.save();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kRed));
    if (ImGui::MenuItem(with_icon(Icon::Close, tr("Remove")).c_str())) {
      remove(target_);
    }
    ImGui::PopStyleColor();
    ImGui::EndPopup();
  }
  // The block dialog: name, purpose, kind (new at sketch_new_pos_, or the block of sketch_target_).
  if (dialog_) {
    dialog_ = false;
    const auto* b = target_.empty() ? nullptr : design_.sketch.find(target_);
    sk_name_ = b != nullptr ? b->name : "";
    sk_purpose_ = b != nullptr ? b->purpose : "";
    sk_kind_ = 0;
    for (std::size_t k = 0; k < kKinds.size(); ++k) {
      if (b != nullptr && b->kind == kKinds[k]) sk_kind_ = static_cast<int>(k);
    }
    sk_ports_.clear();
    if (b != nullptr) {
      for (const auto& p : b->ports) sk_ports_.push_back({dir_index(p.dir), row_text(p), p.dir + " " + p.name});
    }
    sk_port_focus_ = -1;
    if (std::exchange(sk_add_port_, false)) {
      sk_ports_.push_back({0, "", ""});
      sk_port_focus_ = static_cast<int>(sk_ports_.size()) - 1;
    }
    ImGui::OpenPopup("###sketch_block");
  }
  ui::dialog_size(ImVec2(30, 0), ImVec2(18, 0));
  if (ImGui::BeginPopupModal((with_icon(Icon::Sketch, tr("Block of the sketch")) + "###sketch_block").c_str(), nullptr)) {
    ui::dialog_keep_inside();
    bool editing = !target_.empty();
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-1);
    bool enter = ImGui::InputTextWithHint("##sk_name", tr("Name: audio, ui, storage"), &sk_name_, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SetNextItemWidth(-1);
    enter |= ImGui::InputTextWithHint("##sk_purpose", tr("What it does (optional)"), &sk_purpose_,
                                      ImGuiInputTextFlags_EnterReturnsTrue);
    std::array<std::string, 5> labels = {tr("the architect decides"), tr_kind("group"), tr_kind("leaf"), tr_kind("entry"), tr_kind("shared")};
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##sk_kind", labels[static_cast<std::size_t>(sk_kind_)].c_str())) {
      for (std::size_t k = 0; k < labels.size(); ++k) {
        if (ImGui::Selectable(labels[k].c_str(), sk_kind_ == static_cast<int>(k))) sk_kind_ = static_cast<int>(k);
      }
      ImGui::EndCombo();
    }
    // Functions and ports, as the lines of a card: a direction and the rest of the line.
    ImGui::Spacing();
    ui::muted("%s", tr("Functions and ports"));
    const float fs = ImGui::GetFontSize();
    // The rows scroll in their own part when they are many: the fields above and the buttons below stay in sight.
    const float rows_most = std::max(ImGui::GetFrameHeightWithSpacing() * 3.0f, ImGui::GetMainViewport()->WorkSize.y * kDialogShare - fs * 17.0f);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, rows_most));
    ImGui::BeginChild("##sk_ports", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
    int drop = -1;
    for (std::size_t i = 0; i < sk_ports_.size(); ++i) {
      auto& [dir, text, was] = sk_ports_[i];
      ImGui::PushID(static_cast<int>(i));
      ImGui::SetNextItemWidth(fs * 3.6f);
      if (ImGui::BeginCombo("##dir", kDirs[static_cast<std::size_t>(dir)])) {
        for (std::size_t k = 0; k < kDirs.size(); ++k) {
          if (ImGui::Selectable(kDirs[k], dir == static_cast<int>(k))) dir = static_cast<int>(k);
        }
        ImGui::EndCombo();
      }
      ImGui::SameLine();
      const float close_w = ImGui::GetFrameHeight();
      ImGui::SetNextItemWidth(-(close_w + ImGui::GetStyle().ItemSpacing.x));
      if (static_cast<int>(i) == sk_port_focus_) {
        ImGui::SetKeyboardFocusHere();
        sk_port_focus_ = -1;
      }
      enter |= ImGui::InputTextWithHint("##port", dir == 0 ? "update(dt: float) -> void" : "frames Frame[]", &text,
                                        ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::SameLine();
      if (ImGui::Button(icon(Icon::Close), ImVec2(close_w, close_w))) drop = static_cast<int>(i);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr("Remove"));
      ImGui::PopID();
    }
    ImGui::EndChild();
    if (drop >= 0) sk_ports_.erase(sk_ports_.begin() + drop);
    if (ImGui::Button(with_icon(Icon::Plus, tr("Function")).c_str())) {
      sk_ports_.push_back({0, "", ""});
      sk_port_focus_ = static_cast<int>(sk_ports_.size()) - 1;
    }
    ImGui::SameLine();
    if (ImGui::Button(with_icon(Icon::Plus, tr("Port")).c_str())) {
      sk_ports_.push_back({1, "", ""});
      sk_port_focus_ = static_cast<int>(sk_ports_.size()) - 1;
    }
    // The rows as ports: empty ones are left out.
    std::vector<agents::SketchPort> ports;
    std::map<std::string, std::string> renamed;  // "fn update" when the dialog opened → the row's port now
    for (const auto& row : sk_ports_) {
      if (base::trim(row.text).empty()) continue;
      ports.push_back(agents::sketch_port(kDirs[static_cast<std::size_t>(row.dir)], row.text));
      if (!row.was.empty()) renamed[row.was] = ports.back().dir + " " + ports.back().name;
    }
    std::string name(base::trim(sk_name_));
    std::string id = design_.sketch.scope.empty() ? name : design_.sketch.scope + "." + name;
    std::string problem;
    if (!name.empty() && !base::is_ident(name)) problem = tr("Letters a-z, digits and _, a letter first");
    if (problem.empty() && id != target_ && design_.sketch.find(id) != nullptr) problem = tr("There is such a block already");
    if (problem.empty() && m.snap->block(id) != nullptr) problem = tr("There is such a block already");
    std::set<std::string> seen;
    for (const auto& row : sk_ports_) {
      if (!problem.empty()) break;
      const auto text = std::string(base::trim(row.text));
      if (text.empty()) continue;
      const auto p = agents::sketch_port(kDirs[static_cast<std::size_t>(row.dir)], text);
      if (!base::is_ident(p.name)) {
        problem = fmt::format(fmt::runtime(tr("{} {}: a name of letters a-z, digits and _, a letter first")), p.dir, text);
      } else if (!seen.insert(p.dir + " " + p.name).second) {
        problem = fmt::format(fmt::runtime(tr("{} {} is there twice")), p.dir, p.name);
      }
    }
    if (!problem.empty()) ImGui::TextColored(theme::col(theme::kRed), "%s", problem.c_str());
    // Its height follows the rows and the message (up to the window's); the width is the human's.
    if (!ImGui::IsWindowAppearing()) ImGui::SetWindowSize(ImVec2(ImGui::GetWindowWidth(), 0));
    ImGui::Spacing();
    ImGui::BeginDisabled(name.empty() || !problem.empty());
    bool ok = ui::primary_button(editing ? tr("Save") : tr("Add")) || (enter && !name.empty() && problem.empty());
    ImGui::EndDisabled();
    if (ok && !name.empty() && problem.empty()) {
      std::string kind = kKinds[static_cast<std::size_t>(sk_kind_)];
      std::string purpose(base::trim(sk_purpose_));
      design_.remember();
      if (editing) {
        for (auto& sb : design_.sketch.blocks) {
          if (design_.sketch.id_of(sb) != target_) continue;
          sb.name = name;
          sb.purpose = purpose;
          sb.kind = kind;
          sb.ports = ports;
        }
        // A renamed block keeps its dependencies; one that reached a function or port renamed in its row follows it,
        // one whose function or port is gone reaches the block.
        auto follow = [&](std::string& port) {
          if (port.empty()) return;
          auto it = renamed.find(port);
          port = it != renamed.end() ? it->second : std::string();
        };
        for (auto& l : design_.sketch.links) {
          if (l.from == target_) {
            l.from = id;
            follow(l.from_port);
          }
          if (l.to == target_) {
            l.to = id;
            follow(l.to_port);
          }
        }
        design_.placed.erase(target_);
      } else {
        design_.sketch.blocks.push_back({name, purpose, kind, new_pos_.x, new_pos_.y, ports});
      }
      design_.save();
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

void SketchLayer::send(const Model& m) {
  // The same choice as kk_prototype over MCP (agents::plan_prototype_send).
  auto plan = agents::plan_prototype_send(design_.sketch, snapshot_shape(*m.snap), !m.snap->idea.empty());
  if (!plan.error.empty()) {
    design_.msg = plan.error;
    return;
  }
  // design --sketch | expand <group> --sketch | a task
  const std::string message = plan.sent == "task" ? "/task " + plan.text : "/" + base::join(plan.args, " ");
  if (s_.chat.has(message)) {
    design_.msg = tr("The chat has it already");
    return;
  }
  const bool waits = s_.chat.busy();
  bool again = !design_.sketch.sent.empty();
  design_.save();
  bool sent = false;
  if (plan.sent == "task") {
    // A level that has blocks (or what the schema lacks of a sketch sent before): the
    // orchestrator adds it as a change, limited to the group and the blocks outside it that use the new ones
    // (ADR 0034, 0072).
    std::vector<std::string> in;
    for (std::size_t i = 0; i + 1 < plan.args.size(); ++i) {
      if (plan.args[i] == "--block") in.push_back(plan.args[i + 1]);
    }
    ChatScope where = in.empty() ? ChatScope{} : ChatScope{ChatScope::Kind::Block, base::join(in, ", ")};
    sent = s_.chat.send(message, where);
  } else {
    sent = s_.chat.send(message);
  }
  if (!sent) {
    design_.msg = tr("It did not start, see the chat");
  } else {
    // A design or expansion marks the sketch itself when it ends (with the architect's renames);
    // a task is marked here (the orchestrator never reads the sketch).
    if (!again && plan.sent == "task") design_.sketch.sent = plan.sent;
    design_.sketch.sent_at = base::unix_now();
    design_.save();
    design_.msg = waits ? tr("It waits its turn in the chat")
                  : again ? tr("Given to the orchestrator, see the chat")
                          : tr("Given to the architect, see the chat");
  }
  s_.shown.chat = true;
  s_.ask.chat_window = true;
}

void SketchLayer::place_realized(const Model& m) {
  // Once the schema has the blocks of the prototype, each takes the place it was drawn at (once;
  // the human moves it freely after), so the level looks the way the human drew it.
  if (design_.sketch.sent.empty() || m.req.scope != design_.sketch.scope) return;
  std::map<std::string, layout::Pos> add;
  for (const auto& sb : design_.sketch.blocks) {
    auto id = design_.sketch.id_of(sb);
    auto it = design_.sketch.map.find(id);
    std::string real = it != design_.sketch.map.end() ? it->second : id;
    if (m.snap->block(real) == nullptr || design_.positioned.contains(real) || m.manual.contains(real)) continue;
    bool shown = std::any_of(m.graph.nodes.begin(), m.graph.nodes.end(), [&](const layout::Node& n) { return n.id == real; });
    if (!shown) continue;
    add[real] = layout::Pos{sb.x, sb.y, 0, 0};
  }
  if (add.empty()) return;
  auto all = m.manual;
  for (const auto& [id, p] : add) {
    all[id] = p;
    design_.positioned.insert(id);
    apply_[id] = ImVec2(static_cast<float>(p.x), static_cast<float>(p.y));  // at once, not at the next model
  }
  s_.worker.save_positions(m.req.scope.empty() ? "root" : m.req.scope, all);
}

}  // namespace kk::gui
