// The project's own pages of the project window (docs/adr/0082): what the project is, and how it is built, run and
// tested — the commands of karkas.toml, with what Karkas does when one is left empty. Its AI pages are in
// ui_settings.cpp.
#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <optional>

#include "i18n.hpp"
#include "kk/core/text.hpp"
#include "settings_ui.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "widgets.hpp"

namespace kk::gui {

namespace {

// What Karkas does when the command is not set, as the quiet line of its row.
std::string when_empty_text(WhenEmpty w, const ProjectInfo& p, const core::Config& cfg) {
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

void Ui::save_project_command(const std::string& section, const std::string& key, const std::string& value) {
  const std::string v(core::trim(value));
  auto r = core::write_config_value(root_, section, key, v.empty() ? std::nullopt : std::optional<std::string>(v));
  project_msg_failed_ = !r;
  project_msg_ = r ? fmt::format(fmt::runtime(tr("Saved in karkas.toml: [{}] {}")), section, key) : r.error().message;
  // The window, the agents' engine and "build and run" read karkas.toml again.
  reload_models();
  w_.reload_config();
  w_.refresh_run();
}

void Ui::project_about_page(const Model* m) {
  if (root_.empty()) {
    ui::muted("%s", tr("Open a project first."));
    return;
  }
  if (!std::exchange(project_info_read_, true)) project_info_ = read_project_info(root_);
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
    ui::row({.name = p.name.empty() ? root_.filename().string() : p.name,
             .note = p.idea.empty() ? std::string(tr("No idea written in project.ksl")) : p.idea,
             .control = text_button_width(open),
             .icon = Icon::Cube});
    if (ImGui::Button(open)) open_file_tab("project.ksl");
  }
  {
    const char* show = tr("Show");
    ui::row({.name = tr("Folder"), .note = root_.string(), .control = text_button_width(show), .icon = Icon::Folder});
    if (ImGui::Button(show)) w_.open_folder("");
  }
  {
    std::string langs = p.notes ? std::string(tr("Notes")) : p.auto_lang ? std::string(tr("chosen by the code of the blocks at the first build"))
                                                                         : core::join(p.lang_names, ", ");
    if (langs.empty()) langs = p.lang;
    const char* build = tr("Build, run and tests");
    ui::row({.name = tr("Languages"), .note = langs, .control = p.notes ? 0.0f : text_button_width(build), .icon = Icon::Code});
    if (!p.notes && ImGui::Button(build)) settings_page_ = SettingsPage::ProjectBuild;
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
    const auto st = ai_status();
    const std::string how = cfg_.mcp() ? fmt::format(fmt::runtime(tr("through an MCP client: {}")),
                                                     cfg_.mcp_claude_only() ? std::string("Claude Code") : std::string(tr("any")))
                                       : std::string(tr("through the APIs connected here"));
    const char* set = tr("Connections");
    ui::row({.name = tr("The agents work"), .note = how + " · " + st.text, .control = text_button_width(set), .icon = Icon::Chip,
             .note_color = st.ready ? 0 : theme::kOrange});
    if (ImGui::Button(set)) {
      settings_page_ = SettingsPage::AiConnect;
      start_ai_scan();
    }
  }
  ui::group_end();
}

void Ui::project_build_page() {
  if (root_.empty()) {
    ui::muted("%s", tr("Open a project first."));
    return;
  }
  if (!std::exchange(project_info_read_, true)) project_info_ = read_project_info(root_);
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
                        p.lang_names.empty() ? p.lang : core::join(p.lang_names, ", "));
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
      if (core::trim(it->second) != core::trim(value)) save_project_command(section, key, it->second);
    } else if (!ImGui::IsItemActive()) {
      it->second = value;  // karkas.toml may have changed elsewhere
    }
    ImGui::PopID();
  };

  const auto fields = command_fields(p, cfg_);
  ui::group_begin(tr("Commands"));
  for (const auto& f : fields) {
    const std::string note = f.value.empty() ? when_empty_text(f.when_empty, p, cfg_) : fmt::format("karkas.toml: [{}] {}", f.section, f.key);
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
      for (const auto* f : missing) save_project_command(f->section, f->key, f->usual);
    }
    ImGui::Dummy(ImVec2(1, em * 0.6f));
  }

  if (p.generated || (p.cpp && p.own_cmake)) {
    ui::group_begin("C++");
    field("project", "build_dir", cfg_.build_dir == "build" ? std::string() : cfg_.build_dir, tr("Where Karkas builds: build/ when not set"), "build");
    field("project", "cmake_args", cfg_.cmake_args, tr("Added to the CMake configure step"), "-DBUILD_TESTING=ON");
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
