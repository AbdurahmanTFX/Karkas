#include "kk/gui/task_panel.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/snapshot.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/brand.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/settings_ui.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/tiles.hpp"
#include "kk/gui/time_text.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"

namespace kk::gui {

namespace {

constexpr std::size_t kMostBlocks = 8, kMostMissing = 12, kMostSnapshots = 5, kMostFiles = 8;

// What is missing, in the words of the window; the text of the check itself is for the AI and stays under it.
const char* missing_name(const std::string& kind) {
  static const std::map<std::string, const char*, std::less<>> names = {
      {"errors", "The code does not follow the schema"}, {"build", "It does not build"},        {"tests", "Tests fail"},
      {"stub", "A stub in place of code"},               {"no-body", "A function without code"}, {"unwritten", "Designed, not written"},
      {"border", "Its border is not held by a test"},    {"behaviour", "It behaves in another way than before"},
      {"untested", "No tests"},                          {"start", "The program does not start"}, {"empty-window", "The window is empty"}};
  const auto it = names.find(kind);
  return it == names.end() ? kind.c_str() : tr(it->second);
}

void wrapped(const std::string& text, ImU32 color, float width) {
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
  ImGui::TextColored(theme::col(color), "%s", text.c_str());
  ImGui::PopTextWrapPos();
}

// One quiet line in a box of its own.
void quiet(const char* text) {
  const float width = ui::row_free_begin();
  wrapped(text, theme::kTextMuted, width);
  ui::row_free_end();
}

std::string label_of(const edit::Snapshot& s) {
  if (!s.back_to.empty()) return fmt::format(fmt::runtime(tr("before going back to {}")), s.back_to);
  return s.label.empty() ? std::string(tr("without words")) : s.label;
}

}  // namespace

void TaskPanel::draw_window(const Model* m) {
  const bool inside = s_.conversation(m);
  if (m != nullptr) {
    // It is what the window is for here: beside the schema when there is room for both, and when the first blocks have come.
    const bool roomy = ImGui::GetMainViewport()->Size.x > ImGui::GetFontSize() * 110;
    if ((!met_ && roomy) || (was_inside_ && !inside)) s_.shown.chat = !s_.only_looks();
    met_ = true;
    was_inside_ = inside;
  }
  if (!s_.shown.chat || inside) return;
  if (s_.ask.chat_window) {
    ImGui::SetNextWindowFocus();
    s_.ask.chat_window = false;
  }
  if (tiles_.begin(Tile::Chat, tr("Task"), &s_.shown.chat, theme::kSideBg, ImVec2(0, 0))) {
    if (tiles_.alone()) {
      ImGui::SetCursorPos(ImVec2(ImGui::GetFontSize() * 0.9f, 8));
      if (tiles_.header(Tile::Chat, tr("Task"))) s_.shown.chat = false;
    }
    if (m != nullptr) draw(*m, false);
  }
  ImGui::End();
}

void TaskPanel::draw(const Model& m, bool inside_editor) {
  if (!ai_.scanned() && !ai_.scanning()) ai_.start_scan();
  s_.ask.chat_box = false;  // there is no box here to write in
  const float fs = ImGui::GetFontSize();
  const float pad = std::round(fs * 0.9f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::BeginChild("task", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  const float room = ImGui::GetContentRegionAvail().x - pad * 2;
  const float width = inside_editor ? std::min(room, fs * 44) : room;
  ImGui::SetCursorPos(ImVec2(pad + std::max(0.0f, (room - width) * 0.5f), inside_editor ? fs * 2 : fs * 0.4f));
  ImGui::BeginChild("column", ImVec2(width, 0), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoBackground);
  if (inside_editor) greeting(m, width);
  clients();
  if (!inside_editor || m.work->files > 0) changed(m);
  if (!inside_editor) verdict(m);
  waiting(m);
  if (!m.work->snapshots.empty()) ways_back(m);
  ImGui::Dummy(ImVec2(1, fs));
  ImGui::EndChild();
  ask_back(m);
  ImGui::EndChild();
}

// An empty project: what happens now, and where.
void TaskPanel::greeting(const Model& m, float width) {
  const float fs = ImGui::GetFontSize();
  auto* dl = ImGui::GetWindowDrawList();
  const ImVec2 at = ImGui::GetCursorScreenPos();
  const float logo = fs * 3.4f;
  draw_logo(dl, ImVec2(at.x + width * 0.5f, at.y + logo * 0.5f), logo, -1.0f, 1.0f);
  ImFont* big = theme::display_font();
  const float size = std::round(fs * (width > fs * 26 ? 1.7f : 1.35f));
  const char* title = tr("What are we building?");
  const float tw = big->CalcTextSizeA(size, FLT_MAX, 0, title).x;
  dl->AddText(big, size, ImVec2(at.x + (width - tw) * 0.5f, at.y + logo + fs), ImGui::GetColorU32(theme::col(theme::kText)), title);
  ImGui::Dummy(ImVec2(width, logo + fs + size + fs * 0.6f));
  const std::string text = tr("Tell your AI in its own chat. The blocks it designs come here, and so does everything it changes.");
  const float w = std::min(width, fs * 34), left = ImGui::GetCursorPosX();
  for (const char *p = text.data(), *end = p + text.size(); p < end;) {  // each line in the middle
    const char* stop = std::max(p + 1, ImGui::GetFont()->CalcWordWrapPositionA(fs / ImGui::GetFont()->FontSize, p, end, w));
    ImGui::SetCursorPosX(left + (width - ImGui::CalcTextSize(p, stop).x) * 0.5f);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kTextMuted));
    ImGui::TextUnformatted(p, stop);
    ImGui::PopStyleColor();
    for (p = stop; p < end && *p == ' ';) ++p;
  }
  ImGui::Dummy(ImVec2(1, fs * 0.6f));
  std::size_t outside = 0;  // code that no block has yet
  for (const auto& d : m.snap->drift) outside += d.code == "D06" && d.block.empty() ? 1U : 0U;
  if (outside > 0) {
    ui::group_begin("");
    ui::row({.name = tr("Make blocks of this code"), .note = fmt::format(fmt::runtime(tr("Code files without blocks: {}")), outside),
             .control = ui::icon_button_width(Icon::Schema, tr("Make them")), .icon = Icon::File});
    if (ui::icon_button("import", Icon::Schema, nullptr, false, tr("Make them"))) s_.run_command("/import");
    ui::group_end();
  }
}

void TaskPanel::clients() {
  ui::group_begin(tr("Your AI"));
  std::size_t rows = 0;
  const auto& found = ai_.found().clients;
  const bool any = std::ranges::any_of(found, [](const auto& c) { return c.connected && c.dead_command.empty(); });
  for (const auto& c : found) {
    if (c.id == "generic" || (any ? !c.connected : !c.found)) continue;
    ++rows;
    ImGui::PushID(c.id.c_str());
    if (c.connected && c.dead_command.empty()) {
      ui::row({.name = c.name, .note = tr("works here: write to it in its own chat"), .icon = Icon::Agent, .icon_color = theme::kGreen});
    } else {
      const char* label = c.connected ? tr("Connect again") : tr("Connect");
      ui::row({.name = c.name, .note = c.connected ? tr("its entry starts a program that is gone") : tr("not connected"),
               .control = ui::icon_button_width(Icon::Plus, label), .icon = Icon::Agent, .note_color = c.connected ? theme::kOrange : 0});
      if (ui::icon_button("connect", Icon::Plus, nullptr, false, label)) ai_.connect_client(c.id, false);
    }
    ImGui::PopID();
  }
  if (rows == 0) {
    quiet(ai_.scanning() ? tr("Searching...") : tr("No AI with a chat of its own was found on this computer: Claude Code, Codex, Cursor and others can work here."));
  }
  if (ui::row_button("others", Icon::Gear, tr("AI settings..."))) s_.open_settings(true, SettingsPage::AiConnect);
  ui::group_end();
  if (const auto& said = ai_.said(); !said.text.empty()) {
    wrapped(said.text + (said.next.empty() ? "" : "\n" + said.next), said.failed ? theme::kRed : theme::kGreen, ImGui::GetContentRegionAvail().x);
  }
}

void TaskPanel::changed(const Model& m) {
  const auto& w = *m.work;
  ui::group_begin(tr("Changes now"));
  if (w.since.empty()) {
    quiet(tr("Nothing was asked here yet: the project is kept before each message to your AI, what changes after it is shown here."));
  } else if (w.files == 0) {
    quiet(tr("Nothing changed since the last message to your AI."));
  }
  for (std::size_t i = 0; i < std::min(w.touched.size(), kMostBlocks); ++i) {
    if (ui::row_button(("b" + w.touched[i]).c_str(), Icon::Cube, w.touched[i].c_str())) s_.go_to(m, w.touched[i]);
  }
  std::string rest = w.touched.size() > kMostBlocks ? fmt::format(fmt::runtime(tr("and {} more")), w.touched.size() - kMostBlocks) : std::string();
  if (w.outside > 0) rest += (rest.empty() ? "" : ", ") + fmt::format(fmt::runtime(tr("files outside the blocks: {}")), w.outside);
  if (!rest.empty()) quiet(rest.c_str());
  ui::group_end();
}

void TaskPanel::verdict(const Model& m) {
  const auto& w = *m.work;
  ui::group_begin(tr("Is it done?"));
  const char* label = m.checking ? tr("Checking...") : tr("Check now");
  ui::Row head{.name = tr("Not checked yet"), .note = tr("the schema, the build, the tests, the start of the program"), .control = ui::icon_button_width(Icon::Check, label), .icon = Icon::Info};
  if (w.done && w.done->checked) {
    const auto n = w.done->missing.size();
    head.name = w.done->ok() ? std::string(tr("Done")) : fmt::format(fmt::runtime(tr("Not done, still open: {}")), n);
    head.note = fmt::format(fmt::runtime(w.done_is_old ? tr("{}, the project is another one since") : tr("checked {}")), ago(w.done->at));
    head.icon = w.done->ok() ? Icon::CheckCircle : Icon::Warning;
    head.icon_color = w.done->ok() ? theme::kGreen : theme::kRed;
    head.note_color = w.done_is_old ? theme::kOrange : 0;
  }
  ui::row(head);
  ImGui::BeginDisabled(m.checking || s_.only_looks());
  if (ui::icon_button("check", Icon::Check, nullptr, false, label)) s_.worker.check_done(karkas_);
  ImGui::EndDisabled();
  if (!m.check_error.empty()) {
    const float width = ui::row_free_begin();
    wrapped(m.check_error, theme::kRed, width);
    ui::row_free_end();
  }
  if (w.done) {
    if (!w.done->ask.empty()) {
      const float width = ui::row_free_begin();
      wrapped(with_icon(Icon::Chat, tr("Your AI asks you:")), theme::kYellow, width);
      wrapped(w.done->ask, theme::kText, width);
      ui::row_free_end();
    }
    for (std::size_t i = 0; i < std::min(w.done->missing.size(), kMostMissing); ++i) {
      const auto& x = w.done->missing[i];
      const bool shown = !x.block.empty() && m.snap->block(x.block) != nullptr;
      const bool other = x.kind == "behaviour" && !m.checking;
      ImGui::PushID(static_cast<int>(i));
      ui::row({.name = x.block.empty() ? std::string(missing_name(x.kind)) : x.block + ": " + missing_name(x.kind), .note = base::replace_all(x.text, "\n", " "),
               .control = (shown ? ui::icon_button_width(Icon::Schema, nullptr) : 0.0f) + (other ? ui::icon_button_width(Icon::Check, tr("Accept")) + 2 : 0.0f)});
      if (shown && ui::icon_button("show", Icon::Schema, tr("Show on the schema"))) s_.go_to(m, x.block);
      if (other) {
        ImGui::SameLine(0, 2);
        if (ui::icon_button("accept", Icon::Check, tr("It is meant to behave so: this code and these tests are right"), false, tr("Accept"))) {
          s_.worker.accept_border(x.block);
          s_.worker.check_done(karkas_);
        }
      }
      ImGui::PopID();
    }
    if (w.done->missing.size() > kMostMissing) quiet(fmt::format(fmt::runtime(tr("and {} more")), w.done->missing.size() - kMostMissing).c_str());
  }
  ui::group_end();
}

void TaskPanel::waiting(const Model& m) {
  ui::group_begin(tr("Changes of the schema"));
  bool by_itself = ai_.cfg().auto_approve;
  ui::row({.name = tr("Approve changes by itself"), .note = tr("each one is checked before, and there is a way back"), .control = ui::switch_width(), .icon = Icon::Bolt});
  if (ui::switch_button("auto", &by_itself)) ai_.set_auto(by_itself);
  for (const auto& c : m.changes) {
    if (c.status.value != "pending") continue;
    ImGui::PushID(c.id.c_str());
    const float show = ui::icon_button_width(Icon::Schema, nullptr), no = ui::icon_button_width(Icon::Close, nullptr), yes = ui::icon_button_width(Icon::Check, tr("Approve"));
    ui::row({.name = c.reason.value.empty() ? c.id : c.reason.value, .note = c.id + ", " + tr("waits for you"), .control = show + no + yes + 4, .icon = Icon::Changes, .icon_color = theme::kOrange});
    if (ui::icon_button("show", Icon::Schema, tr("Show on the schema"))) {
      s_.shown.side = SideView::Changes;
      s_.settings.show_side = true;
      s_.req.change = c.id;
      s_.lit.ghost = true;
      s_.lit.ghost_shown.clear();
    }
    ImGui::SameLine(0, 2);
    if (ui::icon_button("no", Icon::Close, tr("Reject"))) s_.worker.reject_change(c.id);
    ImGui::SameLine(0, 2);
    if (ui::icon_button("yes", Icon::Check, nullptr, true, tr("Approve"))) s_.worker.approve_change(c.id);
    ImGui::PopID();
  }
  ui::group_end();
}

void TaskPanel::ways_back(const Model& m) {
  const auto& all = m.work->snapshots;
  ui::group_begin(tr("The way back"));
  const auto shown = all_snapshots_ ? all.size() : std::min(all.size(), kMostSnapshots);
  for (std::size_t i = 0; i < shown; ++i) {
    const auto& s = all[i];
    ImGui::PushID(s.id.c_str());
    ui::row({.name = label_of(s), .note = when(s.at) + ", " + fmt::format(fmt::runtime(tr("files: {}")), s.files), .control = ui::icon_button_width(Icon::Undo, tr("Go back")), .icon = Icon::Clock});
    ImGui::BeginDisabled(s_.only_looks() || m.checking);
    if (ui::icon_button("back", Icon::Undo, tr("The project as it was before this message"), false, tr("Go back"))) {
      back_to_ = s.id;
      s_.worker.look_back(s.id);
    }
    ImGui::EndDisabled();
    ImGui::PopID();
  }
  if (all.size() > kMostSnapshots &&
      ui::row_button("more", all_snapshots_ ? Icon::ChevronDown : Icon::ChevronRight,
                     all_snapshots_ ? tr("Only the newest ones") : fmt::format(fmt::runtime(tr("Show {} more")), all.size() - kMostSnapshots).c_str())) {
    all_snapshots_ = !all_snapshots_;
  }
  ui::group_end();
}

void TaskPanel::ask_back(const Model& m) {
  if (back_to_.empty()) return;
  const std::string title = std::string(tr("Go back?")) + "###go_back";
  if (!ImGui::IsPopupOpen(title.c_str())) ImGui::OpenPopup(title.c_str());
  ui::dialog_size(ImVec2(34, 0));
  if (!ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
  ui::dialog_keep_inside();
  const float width = ImGui::GetFontSize() * 32;
  const auto it = std::ranges::find(m.work->snapshots, back_to_, &edit::Snapshot::id);
  if (it != m.work->snapshots.end()) wrapped(fmt::format(fmt::runtime(tr("The project will be as it was {}, before: {}")), when(it->at), label_of(*it)), theme::kText, width);
  const bool known = m.back.id == back_to_;
  if (!known) {
    ui::muted("%s", tr("Reading..."));
  } else if (!m.back.error.empty()) {
    wrapped(m.back.error, theme::kRed, width);
  } else if (m.back.lost.empty()) {
    ui::muted("%s", tr("It is like that already."));
  } else {
    const auto files = [&](const char* head, const std::vector<std::string>& list) {
      if (list.empty()) return;
      ImGui::Spacing();
      wrapped(fmt::format("{} {}", head, list.size()), theme::kText, width);
      for (std::size_t i = 0; i < std::min(list.size(), kMostFiles); ++i) ui::muted("%s", ui::ellipsize_path("  " + list[i], width).c_str());
      if (list.size() > kMostFiles) ui::muted("%s", ("  " + fmt::format(fmt::runtime(tr("and {} more")), list.size() - kMostFiles)).c_str());
    };
    files(tr("Files that go away:"), m.back.lost.added);
    files(tr("Files that lose what was written since:"), m.back.lost.edited);
    files(tr("Files that come back:"), m.back.lost.removed);
    ImGui::Spacing();
    wrapped(tr("What is there now is kept too: it stands in the same list, and one more step brings it back."), theme::kTextMuted, width);
  }
  ImGui::Spacing();
  ImGui::BeginDisabled(!known || !m.back.error.empty() || m.back.lost.empty());
  if (ui::primary_button(with_icon(Icon::Undo, tr("Go back")), ImVec2(0, 0), theme::kRed)) {
    s_.worker.go_back(back_to_);
    back_to_.clear();
  }
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) back_to_.clear();
  if (back_to_.empty()) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

}  // namespace kk::gui
