#include "kk/gui/run_panel.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>

#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/run.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/tiles.hpp"
#include "kk/gui/time_text.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"

namespace kk::gui {

namespace {

const theme::Ink kRunGreen{theme::kGreen};

const theme::Ink kStopRed{theme::kRed};

std::string duration_text(double s) {
  if (s < 60) return fmt::format("{:.1f} s", s);
  auto t = static_cast<long>(s);
  return t < 3600 ? fmt::format("{}:{:02}", t / 60, t % 60) : fmt::format("{}:{:02}:{:02}", t / 3600, t / 60 % 60, t % 60);
}

enum class Glyph { Play, Stop };

// A flat square button with a drawn triangle or square: the green "run" and the red "stop" of an IDE.
bool glyph_button(const char* id, Glyph g, ImVec4 color, bool enabled, const char* tooltip) {
  float h = ImGui::GetFrameHeight();
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::BeginDisabled(!enabled);
  bool clicked = ImGui::InvisibleButton(id, ImVec2(h, h));
  ImGui::EndDisabled();
  bool hot = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
  auto* dl = ImGui::GetWindowDrawList();
  if (hot && enabled) {
    dl->AddRectFilled(p, ImVec2(p.x + h, p.y + h), ImGui::IsItemActive() ? theme::with_alpha(theme::kLift, 0.16f) : theme::with_alpha(theme::kLift, 0.09f), 4.0f);
  }
  ImVec4 c = enabled ? color : theme::col(theme::kTextFaint);
  ImU32 col = ImGui::GetColorU32(c);
  ImVec2 m(p.x + h * 0.5f, p.y + h * 0.5f);
  float r = std::round(h * 0.27f);
  if (g == Glyph::Play) {
    // A triangle pointing right, its weight centered (the centroid sits at a third of its width).
    dl->AddTriangleFilled(ImVec2(m.x - r * 0.75f, m.y - r), ImVec2(m.x - r * 0.75f, m.y + r), ImVec2(m.x + r * 1.05f, m.y), col);
  } else {
    float q = r * 0.82f;
    dl->AddRectFilled(ImVec2(m.x - q, m.y - q), ImVec2(m.x + q, m.y + q), col, 1.5f);
  }
  if (hot && tooltip != nullptr) ImGui::SetTooltip("%s", tooltip);
  if (enabled && hot) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  return clicked && enabled;
}

}  // namespace

// --- starting and stopping ---------------------------------------------------------------------

void RunPanel::show_tab() {
  if (!s_.settings.show_bottom) {
    s_.settings.show_bottom = true;
    s_.settings_changed();
  }
  if (!tiles_.tab_visible("run")) tiles_.show_tab("run", true);
  s_.ask.bottom_tab = "run";
}

void RunPanel::start(bool build) {
  follow_ = true;
  show_tab();
  if (s_.run.busy()) {
    // Like "Rerun" of an IDE: the run going on ends first, the new one starts when it has.
    restart_ = true;
    restart_build_ = build;
    s_.run.stop();
    return;
  }
  s_.run.start(build);
}

void RunPanel::stop() {
  restart_ = false;
  s_.run.stop();
}

void RunPanel::follow() {
  if (s_.notes) return;  // notes are not built or run (ADR 0038)
  if (restart_ && !s_.run.busy()) {
    restart_ = false;
    s_.run.start(restart_build_);
  }
  // The run ended: the build folder holds new programs (the editor offers them).
  bool busy = s_.run.busy();
  if (was_busy_ && !busy) s_.worker.refresh_run();
  was_busy_ = busy;
}

void RunPanel::save_command(const std::string& command) {
  auto cmd = std::string(base::trim(command));
  auto r = project::write_config_value(s_.root, "project", "run_command", cmd.empty() ? std::nullopt : std::optional<std::string>(cmd));
  msg_ = r ? "" : r.error().message;
  if (r) edit_ = false;
  s_.worker.reload_config();
  s_.worker.refresh_run();
}

std::string RunPanel::status_text() const {
  auto t = duration_text(s_.run.elapsed());
  switch (s_.run.phase()) {
    case RunPhase::Building:
      return s_.run.stopping() ? std::string(tr("Stopping...")) : fmt::format(fmt::runtime(tr("Building... {}")), t);
    case RunPhase::Running:
      return s_.run.stopping() ? std::string(tr("Stopping..."))
                              : fmt::format(fmt::runtime(tr("Running: {}, {}")), s_.run.program(), t);
    case RunPhase::Idle:
      break;
  }
  auto e = s_.run.last_end();
  if (!e.ended) return tr("Not run yet");
  if (e.nothing_to_run) return tr("Name the program to run");
  if (e.build_failed) return fmt::format(fmt::runtime(tr("Build failed, {}")), t);
  if (e.stopped) return fmt::format(fmt::runtime(tr("Stopped, {}")), t);
  if (e.signal != 0) return fmt::format(fmt::runtime(tr("Ended by signal {}, {}")), e.signal, t);
  return fmt::format(fmt::runtime(tr("Exit code {}, {}")), e.exit_code, t);
}

// --- menu bar and status bar -------------------------------------------------------------------

void RunPanel::menu(const Model* m) {
  if (s_.notes || !ImGui::BeginMenu(tr("Run"))) return;
  bool can = m != nullptr;
  bool busy = can && s_.run.busy();
  if (ImGui::MenuItem(with_icon(Icon::Play, busy ? tr("Build and run again") : tr("Build and run")).c_str(), nullptr, false, can)) start(true);
  if (ImGui::MenuItem(with_icon(Icon::Play, tr("Run without building")).c_str(), nullptr, false, can)) start(false);
  if (ImGui::MenuItem(with_icon(Icon::Stop, tr("Stop")).c_str(), nullptr, false, busy)) stop();
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Pencil, tr("Program to run...")).c_str(), nullptr, false, can)) {
    show_tab();
    edit_ = true;
    edit_focus_ = true;
    edit_buf_ = m->run.run_command.empty() ? m->run.shown : m->run.run_command;
    s_.worker.refresh_run();
  }
  if (ImGui::MenuItem(with_icon(Icon::Play, tr("Show the Run tab")).c_str(), nullptr, false, can)) show_tab();
  // Agents on the whole project, through the chat (their output shows there).
  ImGui::Separator();
  if (ImGui::MenuItem(with_icon(Icon::Ticket, tr("Run the ready tickets")).c_str())) s_.run_command("/ticket run-ready");
  if (ImGui::MenuItem(with_icon(Icon::Agent, tr("Improve the imported schema (estimate first)")).c_str())) {
    s_.run_command("/adapt all --dry-run");
  }
  // Karkas Hub (docs/adr/0066): only with a Hub address (a test Hub: karkas login --hub <url>).
  const bool hub = !ai_.cfg().hub_url.empty();
  if (ImGui::MenuItem(with_icon(Icon::Send, tr("Publish to Karkas Hub")).c_str(), nullptr, false, hub)) s_.run_command("/hub publish");
  if (ImGui::MenuItem(with_icon(Icon::Files, tr("My projects on Karkas Hub")).c_str(), nullptr, false, hub)) s_.run_command("/hub projects");
  if (!hub) ImGui::SetItemTooltip("%s", tr("Karkas Hub is not available yet"));
  ImGui::EndMenu();
}

float RunPanel::draw_buttons(const Model* m, float right, float y) {
  if (m == nullptr || s_.notes) return right;
  if (!info_asked_) {
    info_asked_ = true;
    s_.worker.refresh_run();
  }
  const bool busy = s_.run.busy();
  const float h = ImGui::GetFrameHeight();
  const float gap = 4;
  ImGui::PushID("run_buttons");
  if (busy) {  // there is something to stop
    right -= h;
    ImGui::SetCursorScreenPos(ImVec2(right, y));
    if (glyph_button("##stop", Glyph::Stop, kStopRed, true, tr("Stop"))) stop();
    right -= gap;
  }
  right -= h;
  ImGui::SetCursorScreenPos(ImVec2(right, y));
  std::string tip = busy ? tr("Build and run again") : tr("Build and run");
  if (m->run.known && m->run.error.empty() && !m->run.shown.empty()) tip += "\n" + m->run.shown;
  if (glyph_button("##run", Glyph::Play, kRunGreen, true, tip.c_str())) start(true);
  ImGui::PopID();
  return right;
}

void RunPanel::status_item(const Model* m) {
  (void)m;
  if (s_.notes || !s_.run.busy()) return;
  // The same flat item as the rest of the status bar.
  std::string text = with_icon(Icon::Play, status_text());
  ImVec2 ts = ImGui::CalcTextSize(text.c_str());
  ImVec2 p = ImGui::GetCursorScreenPos();
  float h = ImGui::GetWindowHeight();
  ImVec2 size(ts.x + 12, h);
  ImGui::SetCursorScreenPos(ImVec2(p.x, ImGui::GetWindowPos().y));
  ImGui::InvisibleButton("st_run", size);
  bool hot = ImGui::IsItemHovered();
  auto* dl = ImGui::GetWindowDrawList();
  ImVec2 a = ImGui::GetItemRectMin();
  if (hot) dl->AddRectFilled(a, ImVec2(a.x + size.x, a.y + size.y), theme::with_alpha(theme::kLift, 0.09f));
  dl->AddText(ImVec2(a.x + 6, a.y + (h - ts.y) * 0.5f), ImGui::GetColorU32(s_.run.phase() == RunPhase::Running ? kRunGreen : theme::col(theme::kYellow)),
              text.c_str());
  if (ImGui::IsItemClicked()) show_tab();
  ImGui::SameLine(0, 2);
}

// --- the Run tab -----------------------------------------------------------------------------------

void RunPanel::program_line(const Model& m) {
  const auto& info = m.run;
  if (!edit_) {
    // The button stays inside the panel: the text before it gets the rest of the line, and when that is too
    // little the button goes to a line of its own.
    const char* change = info.error.empty() ? tr("Change") : tr("Name the program");
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float room = ImGui::GetContentRegionAvail().x - ui::icon_button_width(Icon::Pencil, nullptr) - gap;
    const bool beside = room > ImGui::GetFontSize() * 14;
    ImGui::AlignTextToFramePadding();
    if (!info.known) {
      ui::muted("%s", tr("looking for the program..."));
      return;
    }
    if (!info.error.empty()) {
      ImGui::PushTextWrapPos(beside ? ImGui::GetCursorPosX() + room : 0.0f);
      ImGui::TextColored(theme::col(theme::kOrange), "%s", tr("No program to run"));
      ImGui::PopTextWrapPos();
    } else {
      const float x0 = ImGui::GetCursorPosX();
      ui::muted("%s", tr("Program:"));
      ImGui::SameLine();
      ImGui::PushFont(theme::mono_font());
      const float left = (beside ? room : ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - x0) - (ImGui::GetCursorPosX() - x0);
      ImGui::TextUnformatted(ui::ellipsize(info.shown, std::max(left, ImGui::GetFontSize() * 4)).c_str());
      ImGui::PopFont();
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
        ImGui::SetTooltip("%s\n%s", info.shown.c_str(),
                          info.run_command.empty() ? tr("The program of the entry block")
                                                   : tr("run_command of karkas.toml"));
      }
    }
    if (beside) ImGui::SameLine();
    if (ui::icon_button("run_edit", Icon::Pencil, change)) {
      edit_ = true;
      edit_focus_ = true;
      edit_buf_ = info.run_command.empty() ? info.shown : info.run_command;
      s_.worker.refresh_run();
    }
    return;
  }
  // The editor: one command line, run by sh from the project root after the build.
  ui::muted("%s", tr("Command"));
  ImGui::PushFont(theme::mono_font());
  ImGui::SetNextItemWidth(-1);
  if (edit_focus_) {
    ImGui::SetKeyboardFocusHere();
    edit_focus_ = false;
  }
  bool enter = ImGui::InputTextWithHint("##run_cmd", "build/<program> --argument", &edit_buf_, ImGuiInputTextFlags_EnterReturnsTrue);
  bool escape = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape);
  ImGui::PopFont();
  bool save = ui::primary_button(with_icon(Icon::Check, tr("Save"))) || enter;
  ImGui::SameLine();
  if (ImGui::Button(tr("Cancel")) || escape) {
    edit_ = false;
    msg_.clear();
  }
  if (!info.generated.empty()) {
    ImGui::SameLine();
    if (ImGui::Button(with_icon(Icon::Undo, tr("The program Karkas builds")).c_str())) save_command("");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
      ImGui::SetTooltip("%s", fmt::format(fmt::runtime(tr("Remove run_command: run {}")), info.generated).c_str());
    }
  }
  if (save) {
    // The generated program itself needs no run_command: it stays the default.
    std::string cmd(base::trim(edit_buf_));
    save_command(cmd == info.generated ? std::string() : cmd);
  }
  if (!msg_.empty()) ImGui::TextColored(theme::col(theme::kRed), "%s", msg_.c_str());
  if (!info.candidates.empty()) {
    ui::muted("%s", tr("Built:"));
    for (const auto& c : info.candidates) {
      ImGui::SameLine();
      if (ImGui::SmallButton(c.c_str())) edit_buf_ = c;
    }
  }
}

void RunPanel::draw(const Model& m) {
  bool busy = s_.run.busy();
  // First line: run, stop, the state; clear and copy on the right.
  if (ui::icon_button("run_go", Icon::Play, busy ? tr("Run again") : tr("Run"))) {
    start(true);
  }
  ImGui::SameLine(0, 4);
  ImGui::BeginDisabled(!busy);
  if (ui::icon_button("run_stop", Icon::Stop, tr("Stop"))) stop();
  ImGui::EndDisabled();
  ImGui::SameLine(0, 12);
  ImGui::AlignTextToFramePadding();
  auto e = s_.run.last_end();
  ImVec4 sc = theme::col(theme::kText);
  if (busy) {
    sc = s_.run.phase() == RunPhase::Running ? kRunGreen : theme::col(theme::kYellow);
  } else if (e.ended) {
    bool good = e.started && !e.stopped && e.signal == 0 && e.exit_code == 0;
    sc = good ? kRunGreen : (e.stopped ? theme::col(theme::kText) : kStopRed);
  }
  {  // Cut before the two buttons at the right end; the whole text is in the tooltip.
    const std::string status = status_text();
    const std::string shown = ui::ellipsize(status, ImGui::GetContentRegionAvail().x - (ui::icon_button_width(Icon::Copy, nullptr) * 2 + 16));
    ImGui::TextColored(sc, "%s", shown.c_str());
    if (shown != status && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", status.c_str());
  }
  if (serial_ != s_.run.serial()) {
    serial_ = s_.run.serial();
    auto before = cache_.size();
    cache_ = s_.run.lines();
    if (cache_.size() < before) {  // a new run, or cleared: from the top, following again
      follow_ = true;
      last_scroll_ = 0.0f;
    }
  }
  std::string partial = s_.run.partial_line();
  {
    ImGui::SameLine(ImGui::GetContentRegionMax().x - ui::icon_button_width(Icon::Copy, nullptr) * 2 - 4);
    if (ui::icon_button("run_copy", Icon::Copy, tr("Copy the output"))) {
      std::string all;
      for (const auto& l : cache_) all += l.text + "\n";
      ImGui::SetClipboardText((all + partial).c_str());
    }
    ImGui::SameLine(0, 4);
    ImGui::BeginDisabled(busy || cache_.empty());
    if (ui::icon_button("run_clear", Icon::Trash, tr("Clear the output"))) s_.run.clear();
    ImGui::EndDisabled();
  }
  program_line(m);
  ImGui::Separator();
  // The output; with a line of input under it while the program runs.
  float input_h = s_.run.phase() == RunPhase::Running ? ImGui::GetFrameHeightWithSpacing() : 0.0f;
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));
  ImGui::BeginChild("run_out", ImVec2(0, -input_h), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar);
  ImGui::PopStyleVar();
  ImGui::PushFont(theme::mono_font());
  auto color = [](RunLine::Kind k) {
    switch (k) {
      case RunLine::Kind::Info: return theme::col(theme::kAccentSoft);
      case RunLine::Kind::Warning: return theme::col(theme::kOrange);
      case RunLine::Kind::Error: return theme::col(theme::kRed);
      case RunLine::Kind::Out: break;
    }
    return theme::col(theme::kText);
  };
  std::string end_line;
  ImVec4 end_color = theme::col(theme::kTextMuted);
  if (!busy && e.ended && !cache_.empty()) {
    end_line = status_text();
    end_color = sc;
  }
  int extra = (partial.empty() ? 0 : 1) + (end_line.empty() ? 0 : 1);
  ImGuiListClipper clip;
  clip.Begin(static_cast<int>(cache_.size()) + extra);
  while (clip.Step()) {
    for (int i = clip.DisplayStart; i < clip.DisplayEnd; ++i) {
      auto n = static_cast<int>(cache_.size());
      if (i < n) {
        const auto& l = cache_[static_cast<std::size_t>(i)];
        ImGui::PushStyleColor(ImGuiCol_Text, color(l.kind));
        ImGui::TextUnformatted(l.kind == RunLine::Kind::Info ? ("· " + l.text).c_str() : l.text.c_str());
        ImGui::PopStyleColor();
      } else if (i == n && !partial.empty()) {
        ImGui::TextUnformatted(partial.c_str());
      } else {
        ImGui::TextColored(end_color, "%s", ("— " + end_line).c_str());
      }
    }
  }
  // Follow the newest lines while the view is at the bottom; scrolling up (wheel or scroll bar)
  // stops following, scrolling back to the bottom follows again.
  float scroll = ImGui::GetScrollY();
  if (scroll < last_scroll_ - 1.0f) follow_ = false;
  if (scroll >= ImGui::GetScrollMaxY() - 2.0f) follow_ = true;
  if (follow_) ImGui::SetScrollHereY(1.0f);
  last_scroll_ = scroll;
  ImGui::PopFont();
  if (ImGui::BeginPopupContextWindow("run_menu")) {
    std::string all;
    for (const auto& l : cache_) all += l.text + "\n";
    if (ImGui::MenuItem(with_icon(Icon::Copy, tr("Copy the output")).c_str())) ImGui::SetClipboardText(all.c_str());
    if (ImGui::MenuItem(with_icon(Icon::Trash, tr("Clear the output")).c_str(), nullptr, false, !busy)) s_.run.clear();
    ImGui::EndPopup();
  }
  ImGui::EndChild();
  ImGui::PopStyleColor();
  if (s_.run.phase() == RunPhase::Running) {
    ImGui::PushFont(theme::mono_font());
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputTextWithHint("##run_input", tr("Input for the program"), &input_,
                                 ImGuiInputTextFlags_EnterReturnsTrue)) {
      if (s_.run.send_input(input_)) input_.clear();
      follow_ = true;
      ImGui::SetKeyboardFocusHere(-1);
    }
    ImGui::PopFont();
  }
}

}  // namespace kk::gui
