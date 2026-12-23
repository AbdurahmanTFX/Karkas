#include "kk/gui/project_info.hpp"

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
  out.own_cmake = analysis::has_own_cmake(root);
  const auto s = project::load_schema(root);
  out.generated = s ? analysis::generates_cmake(*s) : out.cpp && !out.own_cmake;
  return out;
}

std::vector<CommandField> command_fields(const ProjectInfo& p, const project::Config& cfg) {
  const auto words = base::split(p.lang, ' ');
  const auto usual = edit::usual_commands(words.empty() ? std::string() : std::string(base::trim(words.front())));
  auto pick = [&](WhenEmpty normal) { return p.auto_lang ? WhenEmpty::SettledFirst : normal; };
  std::vector<CommandField> out;
  out.push_back({"project", "build_command", cfg.build_command,
                 pick(p.own_cmake   ? WhenEmpty::OwnCmake
                      : p.generated ? WhenEmpty::GeneratedBuild
                      : p.cpp       ? WhenEmpty::NeedsCommand
                                    : WhenEmpty::NothingToBuild),
                 usual.build,
                 p.cpp && !p.own_cmake && !p.generated ? "make" : usual.build.empty() ? usual.build_hint : usual.build});
  out.push_back({"project", "run_command", cfg.run_command, pick(p.generated ? WhenEmpty::EntryProgram : WhenEmpty::NoProgram), usual.run,
                 usual.run.empty() ? usual.run_hint : usual.run});
  out.push_back({"test", "command", cfg.test_command,
                 pick(p.generated ? WhenEmpty::GeneratedTests : p.own_cmake && p.cpp ? WhenEmpty::Ctest : WhenEmpty::NoTests), usual.test, usual.test});
  return out;
}

}  // namespace kk::gui
