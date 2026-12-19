#include "project_info.hpp"

#include "kk/code/cmake.hpp"
#include "kk/code/init.hpp"
#include "kk/core/config.hpp"
#include "kk/core/lang.hpp"
#include "kk/core/model.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/text.hpp"

namespace kk::gui {

ProjectInfo read_project_info(const std::filesystem::path& root) {
  ProjectInfo out;
  auto text = core::read_file(root / "project.ksl");
  if (!text) {
    out.error = text.error().message;
    return out;
  }
  auto p = core::parse_project_text(*text, "project.ksl");
  if (!p) {
    out.error = p.error().str();
    return out;
  }
  out.name = p->name;
  out.idea = p->idea.value;
  out.lang = p->lang.value;
  for (const auto* l : core::project_languages(*p)) out.lang_names.push_back(l->name);
  for (const auto& r : p->rules) out.rules.push_back(r.text);
  const std::string lang = core::to_lower(core::trim(out.lang));
  out.auto_lang = lang == "auto";
  out.notes = lang == "notes";
  out.cpp = core::project_has_cpp(*p);
  out.own_cmake = code::has_own_cmake(root);
  return out;
}

std::vector<CommandField> command_fields(const ProjectInfo& p, const core::Config& cfg) {
  const auto words = core::split(p.lang, ' ');
  const auto usual = code::usual_commands(words.empty() ? std::string() : std::string(core::trim(words.front())));
  const bool generated = p.cpp && !p.own_cmake;  // Karkas writes its CMake (ADR 0016)
  auto pick = [&](WhenEmpty normal) { return p.auto_lang ? WhenEmpty::SettledFirst : normal; };
  std::vector<CommandField> out;
  out.push_back({"project", "build_command", cfg.build_command,
                 pick(p.own_cmake ? WhenEmpty::OwnCmake : generated ? WhenEmpty::GeneratedBuild : WhenEmpty::NothingToBuild), usual.build,
                 usual.build.empty() ? usual.build_hint : usual.build});
  out.push_back({"project", "run_command", cfg.run_command, pick(generated ? WhenEmpty::EntryProgram : WhenEmpty::NoProgram), usual.run,
                 usual.run.empty() ? usual.run_hint : usual.run});
  out.push_back({"test", "command", cfg.test_command,
                 pick(generated ? WhenEmpty::GeneratedTests : p.cpp ? WhenEmpty::Ctest : WhenEmpty::NoTests), usual.test, usual.test});
  return out;
}

}  // namespace kk::gui
