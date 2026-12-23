// Prototype mode of karkas-gui (docs/adr/0035): the human sketches ghost blocks and their
// dependencies on a level, writes the idea, and approves: the architect designs the level from
// both (karkas design|expand --sketch) — or, on a level that has blocks, the orchestrator adds
// them (karkas task) — and the program checks the sketch is kept. The sketch stays on the
// schema: blocks the schema has now take the places they were drawn at, the rest stay ghosts.
#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cfloat>

#include "dialog_fit.hpp"
#include "i18n.hpp"
#include "icons.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "widgets.hpp"

namespace kk::gui {

namespace {

const theme::Ink kSketchCol{theme::kPurple};
constexpr std::array<const char*, 5> kKinds = {"", "group", "leaf", "entry", "shared"};
constexpr std::array<const char*, 3> kDirs = {"fn", "in", "out"};  // the rows of the block dialog

int dir_index(const std::string& dir) { return dir == "in" ? 1 : dir == "out" ? 2 : 0; }

// What follows the direction in the row of the dialog: "update(dt: float) -> void", "frames Frame[]".
std::string row_text(const agents::SketchPort& p) { return agents::port_line(p).substr(p.dir.size() + 1); }

}  // namespace

agents::SchemaShape snapshot_shape(const index::Snapshot& snap) {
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

void Ui::load_prototype() {
  auto s = agents::load_sketch(root_);
  sketch_ = s ? *s : agents::Sketch{};
  if (!s) sketch_msg_ = s.error().message;
  sketch_placed_.clear();
  sketch_positioned_.clear();
  std::error_code ec;
  sketch_mtime_ = std::filesystem::last_write_time(agents::sketch_path(root_), ec);
}

void Ui::save_prototype() {
  std::error_code ec;
  if (const auto t = std::filesystem::last_write_time(agents::sketch_path(root_), ec); !ec && t != sketch_mtime_) {
    // The command that builds from it has written the file since: that it was given, and the names the architect took, are its words.
    if (const auto now = agents::load_sketch(root_)) {
      sketch_.sent = now->sent;
      sketch_.sent_at = now->sent_at;
      sketch_.map = now->map;
    }
  }
  if (auto r = agents::save_sketch(root_, sketch_); !r) sketch_msg_ = r.error().message;
  sketch_mtime_ = std::filesystem::last_write_time(agents::sketch_path(root_), ec);
}

void Ui::sketch_remember() { sketch_undo_.push(sketch_); }

void Ui::add_block_here() {
  if (!designing()) {
    dialog_ = "add_block";
    target_ = req_.scope;
    return;
  }
  if (!design_here()) enter(sketch_.scope);  // the sketch is drawn on another level: it is added there
  sketch_add_center_ = true;
}

void Ui::undo_sketch() {
  auto before = sketch_undo_.undo();
  if (!before) return;
  sketch_ = std::move(*before);
  sketch_placed_.clear();  // the blocks go back to their places too
  save_prototype();
}

void Ui::set_prototype(bool on) {
  proto_on_ = on;
  if (!on) return;
  load_prototype();
  // A new sketch is drawn on the level shown; an existing one opens its own level.
  if (sketch_.empty()) {
    sketch_.scope = req_.scope;
    sketch_.sent.clear();
    sketch_.map.clear();
  } else if (sketch_.scope != req_.scope) {
    enter(sketch_.scope);
    sketch_msg_ = fmt::format(fmt::runtime(tr("The sketch is on {}")), sketch_.scope.empty() ? std::string("/") : sketch_.scope);
  }
  select_tab_ = "#schema";
}

void Ui::draw_prototype_bar(const Model& m) {
  if (!proto_on_) return;
  // A sketch with nothing on it follows the level shown: design mode draws where the human is.
  if (sketch_.empty() && sketch_.scope != req_.scope) {
    sketch_.scope = req_.scope;
    sketch_.sent.clear();
    sketch_.map.clear();
    sketch_msg_.clear();
  }
  if (sketch_.scope != req_.scope) {
    ImGui::TextColored(kSketchCol, "%s", with_icon(Icon::Sketch, tr("Sketch")).c_str());
    ImGui::SameLine();
    ui::muted("%s", fmt::format(fmt::runtime(tr("drawn on {}")), sketch_.scope.empty() ? std::string("/") : sketch_.scope).c_str());
    ImGui::SameLine();
    if (ui::icon_button("pr_go", Icon::ArrowUp, tr("Open"))) enter(sketch_.scope);
    return;
  }
  // The architect's run writes the sketch too (its renames, "sent"): read it again when it changed.
  if (ImGui::GetTime() - sketch_polled_ > 1.0) {
    sketch_polled_ = ImGui::GetTime();
    std::error_code ec;
    auto t = std::filesystem::last_write_time(agents::sketch_path(root_), ec);
    if (!ec && t != sketch_mtime_) load_prototype();
  }
  place_realized(m);
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(kSketchCol, "%s", with_icon(Icon::Sketch, tr("Sketch")).c_str());
  ImGui::SameLine(0, 10);
  // The idea: what is built (the architect reads it with the sketch).
  ImGui::SetNextItemWidth(std::max(160.0f, ImGui::GetContentRegionAvail().x * 0.42f));
  if (ImGui::InputTextWithHint("##idea", tr("Idea"), &sketch_.idea)) save_prototype();
  // A block is added with the schema's own "+" (the toolbar, the menu of the canvas): in design mode it is the sketch's.
  const std::string send_label = with_icon(Icon::Check, sketch_.sent.empty() ? tr("Give to the architect") : tr("Send again"));
  ui::same_line_if_fits(ui::button_width(send_label.c_str()), 4);
  if (ui::primary_button(send_label, ImVec2(0, 0), ui::filled(theme::kPurple))) send_prototype(m);
  ui::same_line_if_fits(ui::icon_button_width(Icon::Trash, nullptr) + ui::icon_button_width(Icon::Close, nullptr) + 4, 4);
  if (ui::icon_button("pr_clear", Icon::Trash, tr("Clear the sketch"))) {
    sketch_remember();
    (void)agents::clear_sketch(root_);
    sketch_ = agents::Sketch{};
    sketch_.scope = req_.scope;
    sketch_placed_.clear();
    sketch_positioned_.clear();
    sketch_msg_.clear();
  }
  ImGui::SameLine(0, 4);
  if (ui::icon_button("pr_done", Icon::Close, tr("Close, the sketch stays"))) proto_on_ = false;
  // Counts and, once given to the agents, what the schema keeps.
  if (!sketch_.sent.empty()) {
    auto c = agents::check_sketch(sketch_, snapshot_shape(*m.snap));
    const std::string info = fmt::format(fmt::runtime(tr("kept: {}/{} blocks, {}/{} dependencies")), c.kept_blocks(), sketch_.blocks.size(),
                                c.kept_links(), sketch_.links.size());
    ui::muted("%s", info.c_str());
  }
  if (!sketch_msg_.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(theme::kOrange), "%s", sketch_msg_.c_str());
    ImGui::PopTextWrapPos();
  }
  // The dependencies, each removable (they are lines, not items of the canvas).
  if (!sketch_.links.empty()) {
    int remove = -1;
    for (std::size_t i = 0; i < sketch_.links.size(); ++i) {
      const auto& l = sketch_.links[i];
      // "app → saver.load()": an end at a function or port names it.
      auto end = [](const std::string& id, const std::string& port) {
        std::string out(core::last_segment(id));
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
      sketch_remember();
      sketch_.links.erase(sketch_.links.begin() + remove);
      save_prototype();
    }
  }
}

void Ui::sketch_popups(const Model& m) {
  (void)m;
  if (ImGui::BeginPopup("sketch_menu")) {
    ImGui::TextDisabled("%s", sketch_target_.c_str());
    ImGui::Separator();
    if (ImGui::MenuItem(with_icon(Icon::Pencil, tr("Edit...")).c_str())) sketch_dialog_ = true;
    if (ImGui::MenuItem(with_icon(Icon::Plus, tr("Add function or port...")).c_str())) {
      sketch_dialog_ = true;
      sk_add_port_ = true;
    }
    if (ImGui::MenuItem(with_icon(Icon::Link, tr("Remove its dependencies")).c_str())) {
      sketch_remember();
      std::erase_if(sketch_.links, [&](const agents::SketchLink& l) { return l.from == sketch_target_ || l.to == sketch_target_; });
      save_prototype();
    }
    ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kRed));
    if (ImGui::MenuItem(with_icon(Icon::Close, tr("Remove")).c_str())) {
      sketch_remember();
      auto id = sketch_target_;
      std::erase_if(sketch_.blocks, [&](const agents::SketchBlock& b) { return sketch_.id_of(b) == id; });
      std::erase_if(sketch_.links, [&](const agents::SketchLink& l) { return l.from == id || l.to == id; });
      save_prototype();
    }
    ImGui::PopStyleColor();
    ImGui::EndPopup();
  }
  // The block dialog: name, purpose, kind (new at sketch_new_pos_, or the block of sketch_target_).
  if (sketch_dialog_) {
    sketch_dialog_ = false;
    const auto* b = sketch_target_.empty() ? nullptr : sketch_.find(sketch_target_);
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
    bool editing = !sketch_target_.empty();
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
      if (core::trim(row.text).empty()) continue;
      ports.push_back(agents::sketch_port(kDirs[static_cast<std::size_t>(row.dir)], row.text));
      if (!row.was.empty()) renamed[row.was] = ports.back().dir + " " + ports.back().name;
    }
    std::string name(core::trim(sk_name_));
    std::string id = sketch_.scope.empty() ? name : sketch_.scope + "." + name;
    std::string problem;
    if (!name.empty() && !core::is_ident(name)) problem = tr("Letters a-z, digits and _, a letter first");
    if (problem.empty() && id != sketch_target_ && sketch_.find(id) != nullptr) problem = tr("There is such a block already");
    if (problem.empty() && m.snap->block(id) != nullptr) problem = tr("There is such a block already");
    std::set<std::string> seen;
    for (const auto& row : sk_ports_) {
      if (!problem.empty()) break;
      const auto text = std::string(core::trim(row.text));
      if (text.empty()) continue;
      const auto p = agents::sketch_port(kDirs[static_cast<std::size_t>(row.dir)], text);
      if (!core::is_ident(p.name)) {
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
      std::string purpose(core::trim(sk_purpose_));
      sketch_remember();
      if (editing) {
        for (auto& sb : sketch_.blocks) {
          if (sketch_.id_of(sb) != sketch_target_) continue;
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
        for (auto& l : sketch_.links) {
          if (l.from == sketch_target_) {
            l.from = id;
            follow(l.from_port);
          }
          if (l.to == sketch_target_) {
            l.to = id;
            follow(l.to_port);
          }
        }
        sketch_placed_.erase(sketch_target_);
      } else {
        sketch_.blocks.push_back({name, purpose, kind, sketch_new_pos_.x, sketch_new_pos_.y, ports});
      }
      save_prototype();
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

void Ui::send_prototype(const Model& m) {
  // The same choice as kk_prototype over MCP (agents::plan_prototype_send).
  auto plan = agents::plan_prototype_send(sketch_, snapshot_shape(*m.snap), !m.snap->idea.empty());
  if (!plan.error.empty()) {
    sketch_msg_ = plan.error;
    return;
  }
  if (!chat_ || chat_->busy()) {
    sketch_msg_ = tr("The chat is busy, try again when it is done");
    return;
  }
  bool again = !sketch_.sent.empty();
  save_prototype();
  bool sent = false;
  if (plan.sent == "task") {
    // A level that has blocks (or what the schema lacks of a sketch sent before): the
    // orchestrator adds it as a change, limited to the group and the blocks outside it that use the new ones
    // (ADR 0034, 0072).
    std::vector<std::string> in;
    for (std::size_t i = 0; i + 1 < plan.args.size(); ++i) {
      if (plan.args[i] == "--block") in.push_back(plan.args[i + 1]);
    }
    ChatScope where = in.empty() ? ChatScope{} : ChatScope{ChatScope::Kind::Block, core::join(in, ", ")};
    sent = chat_->send(ChatMode::Task, plan.text, where);
  } else {
    sent = chat_->send(ChatMode::Task, "/" + core::join(plan.args, " "));  // design --sketch | expand <group> --sketch
  }
  if (!sent) {
    sketch_msg_ = tr("It did not start, see the chat");
  } else {
    // A design or expansion marks the sketch itself when it ends (with the architect's renames);
    // a task is marked here (the orchestrator never reads the sketch).
    if (!again && plan.sent == "task") sketch_.sent = plan.sent;
    sketch_.sent_at = core::unix_now();
    save_prototype();
    sketch_msg_ = again ? tr("Given to the orchestrator, see the chat")
                        : tr("Given to the architect, see the chat");
  }
  show_chat_ = true;
  chat_window_focus_ = true;
}

void Ui::place_realized(const Model& m) {
  // Once the schema has the blocks of the prototype, each takes the place it was drawn at (once;
  // the human moves it freely after), so the level looks the way the human drew it.
  if (sketch_.sent.empty() || m.req.scope != sketch_.scope) return;
  std::map<std::string, layout::Pos> add;
  for (const auto& sb : sketch_.blocks) {
    auto id = sketch_.id_of(sb);
    auto it = sketch_.map.find(id);
    std::string real = it != sketch_.map.end() ? it->second : id;
    if (m.snap->block(real) == nullptr || sketch_positioned_.contains(real) || m.manual.contains(real)) continue;
    bool shown = std::any_of(m.graph.nodes.begin(), m.graph.nodes.end(), [&](const layout::Node& n) { return n.id == real; });
    if (!shown) continue;
    add[real] = layout::Pos{sb.x, sb.y, 0, 0};
  }
  if (add.empty()) return;
  auto all = m.manual;
  for (const auto& [id, p] : add) {
    all[id] = p;
    sketch_positioned_.insert(id);
    sketch_apply_[id] = ImVec2(static_cast<float>(p.x), static_cast<float>(p.y));  // at once, not at the next model
  }
  w_.save_positions(m.req.scope.empty() ? "root" : m.req.scope, all);
}

}  // namespace kk::gui
