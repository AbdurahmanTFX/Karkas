#include "kk/gui/settings_window.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/ai_pages.hpp"
#include "kk/gui/anim.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/keys.hpp"
#include "kk/gui/project_info.hpp"
#include "kk/gui/settings_pages.hpp"
#include "kk/gui/settings_ui.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"

namespace kk::gui {

namespace {

// What Karkas does when the command is not set, as the quiet line of its row.
std::string when_empty_text(WhenEmpty w, const ProjectInfo& p, const project::Config& cfg) {
  const std::string dir = cfg.build_dir.empty() ? std::string("build") : cfg.build_dir;
  switch (w) {
    case WhenEmpty::GeneratedBuild: return fmt::format(fmt::runtime(tr("Not set: the CMake Karkas writes from the cards, built in {}/")), dir);
    case WhenEmpty::OwnCmake: return fmt::format(fmt::runtime(tr("Not set: the project's own CMakeLists.txt, built in {}/")), dir);
    case WhenEmpty::NothingToBuild: return tr("Not set: nothing is built (a language without a build step)");
    case WhenEmpty::NeedsCommand: return tr("Not set: nothing compiles this code");
    case WhenEmpty::EntryProgram: return fmt::format(fmt::runtime(tr("Not set: the program of the entry block, {}/{}")), dir, p.name);
    case WhenEmpty::NoProgram: return tr("Not set: Run takes the only program built, or asks which one");
    case WhenEmpty::GeneratedTests: return tr("Not set: the doctest tests of the cards, by ctest");
    case WhenEmpty::Ctest: return fmt::format(fmt::runtime(tr("Not set: ctest in {}/")), dir);
    case WhenEmpty::NoTests: return tr("Not set: no tests run");
    case WhenEmpty::SettledFirst: return tr("Not set: chosen with the language at the first build");
  }
  return {};
}

const char* command_name(const std::string& key) {
  if (key == "build_command") return tr("Build command");
  if (key == "run_command") return tr("Run command");
  if (key == "command") return tr("Test command");
  if (key == "build_dir") return tr("Build folder");
  return tr("CMake arguments");
}

float text_button_width(const char* text) { return ui::button_width(text); }

}  // namespace

// --- the window -------------------------------------------------------------------------------------------

void SettingsWindow::draw(const Model* m) {
  if (!s_.shown.settings) return;
  const float em = ImGui::GetFontSize();
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.5f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(std::min(vp->WorkSize.x * 0.94f, em * 66), std::min(vp->WorkSize.y * 0.92f, em * 46)), ImGuiCond_Appearing);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kSideBg));
  ImGui::PushStyleColor(ImGuiCol_Border, theme::kBorderStrong);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
  const bool open = ImGui::Begin((std::string(project_page(s_.shown.page) ? tr("Project") : tr("Settings")) + "###settings_window").c_str(), nullptr,
                                 ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar |
                                     ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
  if (!open) {
    ImGui::End();
    return;
  }
  // Soft shadow around the window.
  const ImVec2 a = ImGui::GetWindowPos();
  const ImVec2 size = ImGui::GetWindowSize();
  const ImVec2 b(a.x + size.x, a.y + size.y);
  auto* under = ImGui::GetBackgroundDrawList(ImGui::GetWindowViewport());
  for (int i = 1; i <= 8; ++i) {
    const float d = static_cast<float>(i) * 2.0f;
    under->AddRect(ImVec2(a.x - d, a.y - d + 4), ImVec2(b.x + d, b.y + d + 4), theme::shade(40 - i * 4), 10 + d, 0, 2.0f);
  }
  if (!ai_pages_.editing() && !keys::listening() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Escape) &&
      !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
    s_.shown.settings = false;
  }

  // The pages: the program's, or the project's (ADR 0082). The AI's three stand under its name.
  struct Page {
    SettingsPage page;
    Icon icon;
    const char* name;
    const char* head;  // a heading over it
  };
  const bool project = project_page(s_.shown.page);
  (project ? s_.shown.project_page : s_.shown.program_page) = s_.shown.page;
  const std::array<Page, 5> program_pages = {{{SettingsPage::Look, Icon::Eye, "Appearance", nullptr},
                                              {SettingsPage::Schema, Icon::Schema, "Schema", nullptr},
                                              {SettingsPage::Keys, Icon::Keyboard, "Keys", nullptr},
                                              {SettingsPage::Account, Icon::User, "Account", nullptr},
                                              {SettingsPage::Guide, Icon::Book, "Reference", "Help"}}};
  std::vector<Page> project_pages = {{SettingsPage::ProjectAbout, Icon::Info, "About the project", nullptr}};
  if (!s_.notes) project_pages.push_back({SettingsPage::ProjectBuild, Icon::Hammer, "Build, run and tests", nullptr});
  project_pages.push_back({SettingsPage::AiConnect, Icon::Link, "Connections", "AI"});
  if (!s_.tool) project_pages.push_back({SettingsPage::AiWho, Icon::Layers, "Who works where", nullptr});
  else if (s_.shown.page == SettingsPage::AiWho) s_.shown.page = SettingsPage::AiConnect;
  project_pages.push_back({SettingsPage::AiMcp, Icon::Agent, "MCP", nullptr});
  const std::span<const Page> pages = project ? std::span<const Page>(project_pages) : std::span<const Page>(program_pages);
  const char* window_name = project ? tr("Project") : tr("Settings");
  const bool narrow = size.x < em * 44;
  const float list_w = std::round(narrow ? em * 3.4f : em * 15);
  auto* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(a, ImVec2(a.x + list_w, b.y), ImGui::GetColorU32(theme::col(theme::kHeaderBg)), 10.0f, ImDrawFlags_RoundCornersLeft);
  dl->AddLine(ImVec2(a.x + list_w, a.y), ImVec2(a.x + list_w, b.y), ImGui::GetColorU32(theme::col(theme::kBorder)));
  float y = a.y + std::round(em * 1.2f);
  if (!narrow) {
    dl->AddText(theme::title_font(), em * 1.1f, ImVec2(a.x + em * 1.2f, y), ImGui::GetColorU32(theme::col(theme::kText)), window_name);
    // The project window says whose it is.
    if (project && !s_.root.empty()) {
      dl->AddText(ImVec2(a.x + em * 1.2f, y + std::round(em * 1.6f)), ImGui::GetColorU32(theme::col(theme::kTextFaint)),
                  ui::ellipsize(s_.root.filename().string(), list_w - em * 2).c_str());
      y += std::round(em * 1.4f);
    }
  }
  y += std::round(em * 2.2f);
  const char* title = "";
  for (const auto& p : pages) {
    if (p.head != nullptr) {
      y += std::round(em * 0.9f);
      if (!narrow) {
        dl->AddText(theme::heading_font(), em * 0.9f, ImVec2(a.x + em * 1.2f, y), ImGui::GetColorU32(theme::col(theme::kTextFaint)), tr(p.head));
        y += std::round(em * 1.7f);
      }
    }
    const float h = std::round(em * 2.3f);
    const ImVec2 ra(a.x + std::round(em * 0.5f), y);
    const ImVec2 rb(a.x + list_w - std::round(em * 0.5f), y + h);
    ImGui::SetCursorScreenPos(ra);
    ImGui::PushID(static_cast<int>(p.page));
    if (ImGui::InvisibleButton("page", ImVec2(rb.x - ra.x, h))) s_.shown.page = p.page;
    ui::hand_on_hover();
    const bool on = s_.shown.page == p.page;
    ui::row_highlight(dl, ImGui::GetItemID(), ra, rb, ImGui::IsItemHovered(), on);
    if (narrow && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tr(p.name));
    const float ty = y + std::round((h - em) * 0.5f);
    dl->AddText(ImVec2(ra.x + em * 0.7f, ty), ImGui::GetColorU32(theme::col(on ? theme::kAccentSoft : theme::kTextMuted)), icon(p.icon));
    if (!narrow) {
      dl->AddText(ImVec2(ra.x + em * 2.5f, ty), ImGui::GetColorU32(theme::col(on ? theme::kText : theme::kTextMuted)),
                  ui::ellipsize(tr(p.name), rb.x - ra.x - em * 3).c_str());
    }
    ImGui::PopID();
    if (on) title = tr(p.name);
    y += h + 2;
  }

  // The page: its name, what is said of it, and the rows. Every page has its own scroll.
  const float head = std::round(em * 4.2f);
  const float px = std::round(em * (narrow ? 1.2f : 2.0f));
  const ImVec2 o(a.x + list_w + 1, a.y);
  dl->AddText(theme::title_font(), em * 1.45f, ImVec2(o.x + px, o.y + std::round((head - em * 1.45f) * 0.5f)), ImGui::GetColorU32(theme::col(theme::kText)), title);
  const float cross = ui::icon_button_width(Icon::Close, nullptr);
  // The place between the name and the cross is the handle of the window.
  ImGui::SetCursorScreenPos(ImVec2(a.x, a.y));
  const bool ai = s_.shown.page == SettingsPage::AiConnect || s_.shown.page == SettingsPage::AiWho || s_.shown.page == SettingsPage::AiMcp;
  float right = b.x - std::round(em * 1.0f) - cross;
  ImGui::SetCursorScreenPos(ImVec2(right, o.y + std::round((head - ImGui::GetFrameHeight()) * 0.5f)));
  if (ui::icon_button("close_settings", Icon::Close, nullptr)) s_.shown.settings = false;
  if (ai && !s_.root.empty()) {
    right -= ui::icon_button_width(Icon::Refresh, nullptr) + 4;
    ImGui::SetCursorScreenPos(ImVec2(right, o.y + std::round((head - ImGui::GetFrameHeight()) * 0.5f)));
    ImGui::BeginDisabled(ai_.scanning());
    if (ui::icon_button("ai_rescan", Icon::Refresh, tr("Look for AIs again"))) {
      ai_.reload();
      ai_.start_scan();
    }
    ImGui::EndDisabled();
  }
  ImGui::SetCursorScreenPos(ImVec2(o.x, o.y));
  ImGui::SetNextItemAllowOverlap();
  ImGui::InvisibleButton("handle", ImVec2(std::max(1.0f, right - o.x - 4), head));
  if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
    const ImVec2 d = ImGui::GetIO().MouseDelta;
    ImGui::SetWindowPos(ImVec2(a.x + d.x, a.y + d.y));
  }
  ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + head));
  ImGui::PushID(static_cast<int>(s_.shown.page));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px, 2));
  ImGui::BeginChild("page", ImVec2(b.x - o.x - 1, b.y - o.y - head - 1), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoBackground);
  ImGui::PopStyleVar();
  const float seen = anim::ease_out(anim::since_change(ImGui::GetID("page_in"), static_cast<ImGuiID>(s_.shown.page) + 1, 0.2f));
  ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * seen);
  bool changed = false;
  switch (s_.shown.page) {
    case SettingsPage::Look: changed |= appearance_page(s_.settings); break;
    case SettingsPage::Schema:
      changed |= schema_page(s_.settings);
      if (m != nullptr && m->snap && ui::icon_button("sizes", Icon::Undo, nullptr, false, tr("Reset block sizes in this view"))) s_.ask.reset_sizes = true;
      break;
    case SettingsPage::Keys: changed |= keys_page(s_.settings); break;
    case SettingsPage::Account: account_page(); break;
    case SettingsPage::Guide: guide_page(0); break;
    case SettingsPage::ProjectAbout: about_page(m); break;
    case SettingsPage::ProjectBuild: build_page(); break;
    default: ai_pages_.draw(m); break;
  }
  ImGui::Dummy(ImVec2(1, em));
  ImGui::PopStyleVar();
  ImGui::EndChild();
  ImGui::PopID();
  if (ai_pages_.editing()) ai_pages_.draw_form();
  if (changed) s_.settings_changed();
  ImGui::End();
}

void SettingsWindow::save_command(const std::string& section, const std::string& key, const std::string& value) {
  const std::string v(base::trim(value));
  auto r = project::write_config_value(s_.root, section, key, v.empty() ? std::nullopt : std::optional<std::string>(v));
  project_msg_failed_ = !r;
  project_msg_ = r ? fmt::format(fmt::runtime(tr("Saved in karkas.toml: [{}] {}")), section, key) : r.error().message;
  // The window, the agents' engine and "build and run" read karkas.toml again.
  ai_.reload();
  s_.worker.reload_config();
  s_.worker.refresh_run();
}

void SettingsWindow::about_page(const Model* m) {
  if (s_.root.empty()) {
    ui::muted("%s", tr("Open a project first."));
    return;
  }
  if (std::exchange(s_.ask.project_info, false)) project_info_ = read_project_info(s_.root);
  const auto& p = project_info_;
  const float em = ImGui::GetFontSize();
  if (!p.error.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(theme::kRed), "%s", with_icon(Icon::Error, "project.ksl: " + p.error).c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(1, em * 0.5f));
  }

  ui::group_begin(tr("The project"));
  {
    const char* open = tr("Open project.ksl");
    ui::row({.name = p.name.empty() ? s_.root.filename().string() : p.name,
             .note = p.idea.empty() ? std::string(tr("No idea written in project.ksl")) : p.idea,
             .control = text_button_width(open),
             .icon = Icon::Cube});
    if (ImGui::Button(open)) s_.open_file("project.ksl");
  }
  {
    const char* show = tr("Show");
    ui::row({.name = tr("Folder"), .note = s_.root.string(), .control = text_button_width(show), .icon = Icon::Folder});
    if (ImGui::Button(show)) s_.worker.open_folder("");
  }
  {
    std::string langs = p.notes ? std::string(tr("Notes")) : p.auto_lang ? std::string(tr("chosen by the code of the blocks at the first build"))
                                                                         : base::join(p.lang_names, ", ");
    if (langs.empty()) langs = p.lang;
    const char* build = tr("Build, run and tests");
    ui::row({.name = tr("Languages"), .note = langs, .control = p.notes ? 0.0f : text_button_width(build), .icon = Icon::Code});
    if (!p.notes && ImGui::Button(build)) s_.shown.page = SettingsPage::ProjectBuild;
  }
  if (m != nullptr && m->snap) {
    int open_tickets = 0;
    for (const auto& t : m->snap->tickets) open_tickets += t.status != "closed" ? 1 : 0;
    ui::row({.name = tr("Schema"),
             .note = fmt::format(fmt::runtime(tr("{} blocks, {} links, {} open tickets")), m->snap->blocks.size(), m->snap->links.size(), open_tickets),
             .icon = Icon::Schema});
  }
  ui::group_end();

  if (!p.rules.empty()) {
    ui::group_begin(tr("Rules of the project"));
    const float w = ui::row_free_begin();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    for (const auto& r : p.rules) ImGui::TextUnformatted(("• " + r).c_str());
    ImGui::PopTextWrapPos();
    ui::muted("%s", tr("Every agent keeps them. They are written in project.ksl."));
    ui::row_free_end();
    ui::group_end();
  }

  ui::group_begin(tr("AI"));
  {
    const auto st = ai_.status();
    const std::string how = s_.tool ? std::string(tr("your AI in its own chat"))
                          : ai_.cfg().mcp() ? fmt::format(fmt::runtime(tr("through an MCP client: {}")),
                                                     ai_.cfg().mcp_claude_only() ? std::string("Claude Code") : std::string(tr("any")))
                                       : std::string(tr("through the APIs connected here"));
    const char* set = tr("Connections");
    ui::row({.name = s_.tool ? tr("Who does the work") : tr("The agents work"), .note = how + " · " + st.text, .control = text_button_width(set), .icon = Icon::Chip,
             .note_color = st.ready ? 0 : theme::kOrange});
    if (ImGui::Button(set)) {
      s_.shown.page = SettingsPage::AiConnect;
      ai_.start_scan();
    }
  }
  ui::group_end();
}

void SettingsWindow::build_page() {
  if (s_.root.empty()) {
    ui::muted("%s", tr("Open a project first."));
    return;
  }
  if (std::exchange(s_.ask.project_info, false)) project_info_ = read_project_info(s_.root);
  const auto& p = project_info_;
  const float em = ImGui::GetFontSize();

  // What Karkas does by itself for this project, in one paragraph.
  std::string about;
  if (p.auto_lang) {
    about = tr("The language is not chosen yet (lang auto): the code of the blocks settles it at the first build, with the usual commands of that "
               "language.");
  } else if (p.own_cmake) {
    about = tr("This project has its own CMakeLists.txt: Karkas builds it as it is and never rewrites it.");
  } else if (p.generated) {
    about = tr("Karkas builds this C++ project itself: it writes CMakeLists.txt and the doctest tests from the cards. Set a command only to build "
               "it your own way.");
  } else if (p.cpp) {
    about = tr("This C/C++ code was imported without a CMakeLists.txt: name the command that builds it, and the ones that run and test it.");
  } else {
    about = fmt::format(fmt::runtime(tr("A project in {}: Karkas builds, runs and tests it with these commands.")),
                        p.lang_names.empty() ? p.lang : base::join(p.lang_names, ", "));
  }
  ImGui::PushTextWrapPos(0);
  ImGui::TextColored(theme::col(theme::kTextMuted), "%s", about.c_str());
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(1, em * 0.6f));

  // One field: typed in, it is written to karkas.toml when it loses the focus or on Enter.
  auto field = [&](const std::string& section, const std::string& key, const std::string& value, const std::string& note, const std::string& hint) {
    const std::string id = section + "." + key;
    ImGui::PushID(id.c_str());
    const float w = ui::row({.name = command_name(key), .note = note, .control = std::min(ImGui::GetContentRegionAvail().x * 0.42f, em * 20)});
    auto [it, fresh] = project_edit_.try_emplace(id, value);
    ImGui::PushFont(theme::mono_font());
    ImGui::SetNextItemWidth(w);
    ImGui::InputTextWithHint("##value", hint.c_str(), &it->second);
    ImGui::PopFont();
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      if (base::trim(it->second) != base::trim(value)) save_command(section, key, it->second);
    } else if (!ImGui::IsItemActive()) {
      it->second = value;  // karkas.toml may have changed elsewhere
    }
    ImGui::PopID();
  };

  const auto fields = command_fields(p, ai_.cfg());
  ui::group_begin(tr("Commands"));
  for (const auto& f : fields) {
    const std::string note = f.value.empty() ? when_empty_text(f.when_empty, p, ai_.cfg()) : fmt::format("karkas.toml: [{}] {}", f.section, f.key);
    field(f.section, f.key, f.value, note, f.example.empty() ? std::string() : f.example);
  }
  ui::group_end();

  // The usual commands of the language, for the fields still empty.
  std::vector<const CommandField*> missing;
  for (const auto& f : fields) {
    if (f.value.empty() && !f.usual.empty()) missing.push_back(&f);
  }
  if (!missing.empty() && !p.lang_names.empty()) {
    std::string list;
    for (const auto* f : missing) list += (list.empty() ? "" : ", ") + f->usual;
    if (ui::icon_button("usual", Icon::Bolt, list.c_str(), false,
                        fmt::format(fmt::runtime(tr("Fill in the usual commands of {}")), p.lang_names.front()).c_str())) {
      for (const auto* f : missing) save_command(f->section, f->key, f->usual);
    }
    ImGui::Dummy(ImVec2(1, em * 0.6f));
  }

  if (p.generated || (p.cpp && p.own_cmake)) {
    ui::group_begin("C++");
    field("project", "build_dir", ai_.cfg().build_dir == "build" ? std::string() : ai_.cfg().build_dir, tr("Where Karkas builds: build/ when not set"), "build");
    field("project", "cmake_args", ai_.cfg().cmake_args, tr("Added to the CMake configure step"), "-DBUILD_TESTING=ON");
    ui::group_end();
  }

  if (!project_msg_.empty()) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(project_msg_failed_ ? theme::kRed : theme::kGreen), "%s",
                       with_icon(project_msg_failed_ ? Icon::Error : Icon::CheckCircle, project_msg_).c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::PushTextWrapPos(0);
  ui::muted("%s", tr("The commands run from the project folder. The agents' build and tests, karkas test and the Run button use them."));
  ImGui::PopTextWrapPos();
}

}  // namespace kk::gui
