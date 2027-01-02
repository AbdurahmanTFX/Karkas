#include "kk/gui/build_page.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <optional>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/builds.hpp"
#include "kk/gui/ai_link.hpp"
#include "kk/gui/choice.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/settings_ui.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"

namespace kk::gui {

namespace {

template <class... A>
std::string say(const char* text, A&&... a) {
  return fmt::format(fmt::runtime(tr(text)), std::forward<A>(a)...);
}

// What Karkas does when the command is not set, as the quiet line of its row.
std::string when_empty_text(WhenEmpty w, const ProjectInfo& p, const project::Config& cfg) {
  const std::string dir = cfg.build_dir.empty() ? std::string("build") : cfg.build_dir;
  switch (w) {
    case WhenEmpty::GeneratedBuild: return say("Empty: CMake from the cards, into {}/", dir);
    case WhenEmpty::OwnCmake: return say("Empty: your CMakeLists.txt, into {}/", dir);
    case WhenEmpty::NothingToBuild: return tr("Empty: nothing has to be built");
    case WhenEmpty::NeedsCommand: return tr("Empty: nothing builds this code");
    case WhenEmpty::EntryProgram: return say("Empty: {}/{}", dir, p.name);
    case WhenEmpty::NoProgram: return tr("Empty: Run finds it or asks");
    case WhenEmpty::GeneratedTests: return tr("Empty: the tests of the cards");
    case WhenEmpty::Ctest: return say("Empty: ctest in {}/", dir);
    case WhenEmpty::NoTests: return tr("Empty: no tests run");
    case WhenEmpty::SettledFirst: return tr("Empty: chosen at the first build");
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

ui::Options all_languages() {
  ui::Options out;
  for (const auto& l : project::languages()) out.emplace_back(l.id, l.name);
  for (const auto& [id, name] : {std::pair("html", "HTML"), std::pair("css", "CSS")}) {
    if (std::ranges::none_of(out, [&](const auto& o) { return o.first == id; })) out.emplace_back(id, name);
  }
  return out;
}

// What Karkas does by itself for this project, in one line.
std::string about(const ProjectInfo& p) {
  if (p.auto_lang) return tr("The code of the blocks settles the language and its build at the first build.");
  if (p.generated) return tr("Karkas writes CMakeLists.txt and the tests of the cards by itself.");
  if (p.build == edit::kCmakeKind) return p.own_cmake ? tr("The project has its own CMakeLists.txt: Karkas builds it as it is.") : tr("Nothing builds this code yet: choose its build or name a command.");
  if (p.build.empty()) return tr("Nothing builds this code yet: choose its build or name a command.");
  if (p.build == edit::kOwnKind) return tr("Karkas builds, runs and tests the project with these commands.");
  const auto it = std::ranges::find(p.kinds, p.build, &edit::BuildKind::id);
  const auto& name = it == p.kinds.end() ? p.build : it->name;
  return it != p.kinds.end() && it->build.empty() ? say("Karkas tests the project with {}.", name) : say("Karkas builds and tests the project with {}.", name);
}

}  // namespace

void BuildPage::done(ProjectInfo& p, const VoidResult& r, const std::string& what) {
  failed_ = !r;
  said_ = r ? what : r.error().message;
  // The window and "build and run" read the card and karkas.toml again.
  ai_.reload();
  s_.worker.reload_config();
  s_.worker.refresh_run();
  p = read_project_info(s_.root);
}

void BuildPage::choose(ProjectInfo& p) {
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() - 6);  // each list stands so far behind the one before it
  ImGui::Dummy(ImVec2(0, 0));
  const auto save = [&](const std::vector<std::string>& langs) { done(p, edit::choose_languages(s_.root, langs), say("Saved in project.ksl: lang {}", base::join(langs, " "))); };
  // The main one, whose build it is; "" = chosen by the code.
  const auto rest = [&p] { return std::vector<std::string>(p.auto_lang || p.langs.empty() ? p.langs.end() : p.langs.begin() + 1, p.langs.end()); };
  if (auto main = p.auto_lang || p.langs.empty() ? std::string() : p.langs.front(); ui::choice("language", tr("Language: by the code"), tr("Chosen by the code"), &main, all_languages())) {
    std::vector<std::string> langs = {main.empty() ? std::string("auto") : main};
    for (const auto& l : rest()) {
      if (l != main && !main.empty()) langs.push_back(l);
    }
    save(langs);
  }
  if (!p.kinds.empty()) {
    ui::Options builds;
    for (const auto& k : p.kinds) builds.emplace_back(k.id, k.name);
    builds.emplace_back(edit::kOwnKind, tr("Own commands"));
    if (auto build = p.build; ui::choice("build", tr("Build"), nullptr, &build, builds)) {
      const auto r = edit::choose_build(s_.root, p.langs.front(), build);
      const auto settings = base::read_file(s_.root / "karkas.toml").value_or("");
      const auto of_ours = "# own (" + p.langs.front();
      const bool kept = build != edit::kOwnKind && (base::contains(settings, of_ours + ")") || base::contains(settings, of_ours + ","));
      done(p, r, say("Saved in project.ksl: build {}", build) + (kept ? std::string(". ") + tr("Own commands bring yours back.") : std::string()));
    }
  }
  if (p.auto_lang || p.langs.empty()) return;
  auto others = all_languages();
  std::erase_if(others, [&](const auto& o) { return o.first == p.langs.front(); });
  if (auto more = rest(); ui::choices("more_languages", tr("More languages"), &more, others)) {
    more.insert(more.begin(), p.langs.front());
    save(more);
  }
}

void BuildPage::field(ProjectInfo& p, const std::string& section, const std::string& key, const std::string& value, const std::string& note, const std::string& hint) {
  const float em = ImGui::GetFontSize();
  const std::string id = section + "." + key;
  ImGui::PushID(id.c_str());
  const float w = ui::row({.name = command_name(key), .note = note, .control = std::min(ImGui::GetContentRegionAvail().x * 0.5f, em * 26)});
  auto [it, fresh] = typed_.try_emplace(id, value);
  ImGui::PushFont(theme::mono_font());
  ImGui::SetNextItemWidth(w);
  ImGui::InputTextWithHint("##value", hint.c_str(), &it->second);
  ImGui::PopFont();
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    if (const std::string v(base::trim(it->second)); v != base::trim(value)) {
      done(p, project::write_config_value(s_.root, section, key, v.empty() ? std::nullopt : std::optional<std::string>(v)), say("Saved in karkas.toml: [{}] {}", section, key));
    }
  } else if (!ImGui::IsItemActive()) {
    it->second = value;  // karkas.toml may have changed elsewhere
  }
  ImGui::PopID();
}

void BuildPage::commands(ProjectInfo& p) {
  const auto cfg = ai_.cfg();
  ui::group_begin(tr("Commands"));
  for (const auto& f : command_fields(p, cfg)) {
    field(p, f.section, f.key, f.value, f.value.empty() ? when_empty_text(f.when_empty, p, cfg) : fmt::format("karkas.toml: [{}] {}", f.section, f.key), f.example);
  }
  ui::group_end();
  if (!p.generated && !(p.cpp && p.own_cmake && cfg.build_command.empty())) return;
  ui::group_begin("CMake");
  field(p, "project", "build_dir", cfg.build_dir == "build" ? std::string() : cfg.build_dir, tr("Where Karkas builds: build/ when not set"), "build");
  field(p, "project", "cmake_args", cfg.cmake_args, tr("Added to the CMake configure step"), "-DBUILD_TESTING=ON");
  ui::group_end();
}

void BuildPage::draw(ProjectInfo& p) {
  const float em = ImGui::GetFontSize();
  choose(p);
  ImGui::Dummy(ImVec2(1, em * 0.3f));
  const auto line = [](const std::string& text, ImU32 color) {
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(theme::col(color), "%s", text.c_str());
    ImGui::PopTextWrapPos();
  };
  line(about(p), theme::kTextMuted);
  if (!p.missing.empty()) line(say("There is no {} in the project yet.", p.missing), theme::kOrange);
  ImGui::Dummy(ImVec2(1, em * 0.6f));
  commands(p);
  if (!said_.empty()) line(with_icon(failed_ ? Icon::Error : Icon::CheckCircle, said_), failed_ ? theme::kRed : theme::kGreen);
}

}  // namespace kk::gui
