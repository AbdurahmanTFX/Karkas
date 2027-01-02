#include "kk/gui/project_info.hpp"

#include <algorithm>

#include "kk/analysis/cmake.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/init.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

ProjectInfo read_project_info(const std::filesystem::path& root) {
  ProjectInfo out;
  auto text = base::read_file(root / "project.ksl");
  if (!text) {
    out.error = text.error().message;
    return out;
  }
  auto p = project::parse_project_text(*text, "project.ksl");
  if (!p) {
    out.error = p.error().str();
    return out;
  }
  out.name = p->name;
  out.idea = p->idea.value;
  out.lang = p->lang.value;
  for (const auto* l : project::project_languages(*p)) out.lang_names.push_back(l->name);
  for (const auto& r : p->rules) out.rules.push_back(r.text);
  const std::string lang = base::to_lower(base::trim(out.lang));
  out.auto_lang = lang == "auto";
  out.notes = lang == "notes";
  out.cpp = project::project_has_cpp(*p);
  const auto cfg = project::load_config(root).value_or(project::Config{});
  if (!out.notes) {
    for (const auto& w : base::split_ws(lang.empty() ? "cpp" : lang)) {
      const auto* l = w == "html" || w == "css" ? nullptr : project::language_by_id(w);
      out.langs.push_back(l != nullptr ? l->id : w);
    }
    out.kinds = edit::build_kinds(out.langs.front(), root);
    out.build = edit::present_build(*p, cfg, root);
    for (const auto& k : out.kinds) {
      if (k.id == out.build) out.missing = edit::missing_file(k, root);
    }
  }
  out.own_cmake = analysis::has_own_cmake(root) && (analysis::built_by_cmake(*p) || cfg.build_command.empty());
  const auto s = project::load_schema(root);
  out.generated = s ? analysis::generates_cmake(*s) : out.cpp && !out.own_cmake;
  if (out.generated) out.missing.clear();  // Karkas writes it
  return out;
}

std::vector<CommandField> command_fields(const ProjectInfo& p, const project::Config& cfg) {
  const auto usual = edit::usual_commands(p.langs.empty() ? std::string() : p.langs.front());
  const auto kind = std::ranges::find(p.kinds, p.build, &edit::BuildKind::id);
  const auto example = [&](const std::string edit::BuildKind::*command, const std::string& command_of_language, const std::string& hint) {
    if (kind != p.kinds.end() && !((*kind).*command).empty()) return (*kind).*command;
    return command_of_language.empty() ? hint : command_of_language;
  };
  auto pick = [&](WhenEmpty normal) { return p.auto_lang ? WhenEmpty::SettledFirst : normal; };
  std::vector<CommandField> out;
  out.push_back({"project", "build_command", cfg.build_command,
                 pick(p.own_cmake   ? WhenEmpty::OwnCmake
                      : p.generated ? WhenEmpty::GeneratedBuild
                      : p.cpp       ? WhenEmpty::NeedsCommand
                                    : WhenEmpty::NothingToBuild),
                 example(&edit::BuildKind::build, usual.build, p.cpp && !p.own_cmake && !p.generated ? "make" : usual.build_hint)});
  out.push_back({"project", "run_command", cfg.run_command, pick(p.generated ? WhenEmpty::EntryProgram : WhenEmpty::NoProgram),
                 example(&edit::BuildKind::run, usual.run, usual.run_hint)});
  out.push_back({"test", "command", cfg.test_command,
                 pick(p.generated ? WhenEmpty::GeneratedTests : p.own_cmake && p.cpp ? WhenEmpty::Ctest : WhenEmpty::NoTests),
                 example(&edit::BuildKind::test, usual.test, {})});
  return out;
}

}  // namespace kk::gui
