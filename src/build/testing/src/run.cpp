#include "kk/build/run.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>

#include "kk/analysis/cmake.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/page.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

bool has_sources(const fs::path& dir) {
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return false;
  for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    std::error_code fec;
    if (!it->is_regular_file(fec)) continue;
    auto ext = it->path().extension().string();
    if (ext == ".cpp" || ext == ".cc" || ext == ".cxx") return true;
  }
  return false;
}

// A program of this system: an executable ELF file (Windows: an .exe, "MZ").
bool is_elf_program(const fs::path& p) {
  if (!base::is_executable(p)) return false;
  std::ifstream in(p, std::ios::binary);
  std::array<char, 4> magic{};
  in.read(magic.data(), magic.size());
#ifdef _WIN32
  return in.gcount() >= 2 && magic[0] == 'M' && magic[1] == 'Z';
#else
  return in.gcount() == 4 && magic == std::array<char, 4>{'\x7f', 'E', 'L', 'F'};
#endif
}

// The program that runs a file of this language; "" for a language whose files are compiled.
std::string interpreter_of(const fs::path& file) {
  const auto* lang = project::language_of(file);
  if (lang == nullptr) return {};
#ifdef _WIN32
  if (lang->id == "python") return "python";
#else
  if (lang->id == "python") return "python3";
  if (lang->id == "bash") return "bash";
#endif
  // JSX is no JavaScript node runs.
  if (lang->id == "javascript" && base::to_lower(file.extension().string()) != ".jsx") return "node";
  if (lang->id == "ruby" || lang->id == "lua" || lang->id == "php" || lang->id == "perl") return lang->id;
  return {};
}

// What the human asked to run when run_command is only the name of a file: its path from the root, else "".
std::string named_file(const fs::path& root, const std::string& command) {
  const std::string name(base::trim(command));
  std::error_code ec;
  if (name.empty() || !fs::is_regular_file(root / name, ec)) return {};
  return name;
}

// The target that is the file `rel`, opened by the browser or run by its interpreter. False when the file is neither.
bool take_file(RunTarget& t, const fs::path& root, const std::string& rel, const std::vector<std::string>& args) {
  if (project::is_html_file(rel)) {
    t.page = (root / rel).lexically_normal();
    t.shown = rel;
    return true;
  }
  const auto with = interpreter_of(rel);
  if (with.empty()) return false;
  const auto program = base::find_installed(with);
  if (program.empty()) {
    t.error = fmt::format("nothing to run: {} needs {}, which is not installed", rel, with);
    return true;
  }
  t.argv = {program, rel};
  t.argv.insert(t.argv.end(), args.begin(), args.end());
  t.shown = with + " " + shell_quote(rel);
  for (const auto& a : args) t.shown += " " + shell_quote(a);
  return true;
}

// "My-Game.exe" and "my_game" are one name.
std::string plain_name(std::string_view name) {
  std::string out;
  for (char c : base::to_lower(name)) {
    if (std::isalnum(static_cast<unsigned char>(c)) != 0) out += c;
  }
  return out;
}

}  // namespace

std::string entry_script(const std::vector<std::string>& files, std::string_view block) {
  std::vector<std::string> scripts;
  for (const auto& f : files) {
    if (!interpreter_of(f).empty()) scripts.push_back(f);
  }
  const std::string own(block.substr(block.rfind('.') + 1));
  for (const auto& name : {std::string("main"), std::string("app"), std::string("index"), std::string("__main__"), std::string("server"),
                           std::string("cli"), own}) {
    for (const auto& f : scripts) {
      if (fs::path(f).stem().string() == name) return f;
    }
  }
  return scripts.size() == 1 ? scripts.front() : std::string();
}

std::string shell_quote(const std::string& word) {
  bool plain = !word.empty() && std::ranges::all_of(word, [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || std::string_view("/._-+=:,@%").find(c) != std::string_view::npos;
  });
  if (plain) return word;
  return "'" + base::replace_all(word, "'", "'\\''") + "'";
}

RunTarget run_target(const project::Schema& schema, const project::Config& cfg, const std::vector<std::string>& args) {
  RunTarget t;
  const fs::path& root = schema.root;
  // The generated program: the entry block's executable, named after the project (5.5).
  const project::Block* entry = nullptr;
  for (const auto& b : schema.blocks) {
    if (b.kind == project::BlockKind::Entry) {
      entry = &b;
      break;
    }
  }
  const bool flat = entry != nullptr && project::flat_block(schema.project, *entry);
  std::string why_not;
  const bool own_build = analysis::has_own_cmake(root) || !cfg.build_command.empty() || (project::project_has_cpp(schema.project) && !analysis::built_by_cmake(schema.project));
  if (own_build) {
    why_not = "the project has its own build, so Karkas does not know which program it makes";
  } else if (entry == nullptr) {
    why_not = "the schema has no entry block (the block with main())";
  } else if (entry->external()) {
    why_not = fmt::format("the entry block {} is imported code built by the project itself", entry->id);
  } else if (project::is_page_project(schema.project)) {  // a browser shows it, no program of the project runs
    std::string page = entry->dir + "/index.html";
    std::error_code ec;
    if (!fs::exists(root / page, ec)) {  // another name: the first page of the folder
      for (const auto& f : project::flat_block_files(schema, *entry)) {
        if (!project::is_html_file(f)) continue;
        page = base::rel_str(root, f);
        break;
      }
    }
    if (fs::exists(root / page, ec)) {
      t.generated = page;
    } else {
      why_not = fmt::format("the project is a page and the entry block {} has none yet (karkas implement writes it)", entry->id);
    }
  } else if (flat) {
    std::vector<std::string> files;
    for (const auto& f : project::flat_block_files(schema, *entry)) files.push_back(base::rel_str(root, f));
    t.generated = entry_script(files, entry->id);
    if (files.empty()) {
      why_not = fmt::format("the entry block {} has no code yet (karkas implement writes it)", entry->id);
    } else if (t.generated.empty()) {
      why_not = fmt::format("Karkas does not know which file of the entry block {} starts the program, or how", entry->id);
    }
  } else if (!has_sources(root / entry->dir / schema.project.dirs.impl)) {
    why_not = fmt::format("the entry block {} has no code yet (karkas implement writes it)", entry->id);
  } else if (schema.project.name.empty()) {
    why_not = "project.ksl names no project";
  } else {
    t.generated = (fs::path(cfg.build_dir) / schema.project.name).generic_string();
#ifdef _WIN32
    t.generated += ".exe";
#endif
  }
  if (!cfg.run_command.empty()) {
    t.command = true;
    // Only the name of a page or of a script: sh would refuse to execute it.
    if (const auto file = named_file(root, cfg.run_command);
        !file.empty() && (project::is_html_file(file) || !base::is_executable(root / file)) && take_file(t, root, file, args)) {
      return t;
    }
    t.shown = cfg.run_command;
#ifdef _WIN32
    // cmd.exe runs the command; the arguments follow it quoted (docs/adr/0046).
    std::string line = base::cmd_exe_command(cfg.run_command);
    for (const auto& a : args) line += " \"" + a + "\"";
    t.argv = {"cmd.exe", "/d", "/s", "/c", line};
#else
    t.argv = {"/bin/sh", "-c", args.empty() ? cfg.run_command : cfg.run_command + " \"$@\"", "sh"};
    t.argv.insert(t.argv.end(), args.begin(), args.end());
#endif
    for (const auto& a : args) t.shown += " " + shell_quote(a);
    return t;
  }
  if (t.generated.empty()) {
    t.error = "nothing to run: " + why_not + "; name the program in karkas.toml as [project] run_command";
    return t;
  }
  if (flat && take_file(t, root, t.generated, args)) return t;
  t.argv = {(root / t.generated).string()};
  t.argv.insert(t.argv.end(), args.begin(), args.end());
  t.shown = t.generated;
  for (const auto& a : args) t.shown += " " + shell_quote(a);
  return t;
}

std::vector<std::string> program_candidates(const fs::path& root, const project::Config& cfg, std::size_t max) {
  struct Found {
    fs::file_time_type time;
    std::string rel;
  };
  std::vector<Found> found;
  auto dir = root / cfg.build_dir;
  std::error_code ec;
  if (!fs::is_directory(dir, ec)) return {};
  constexpr int kMaxDepth = 4;
  for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
       !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
    auto name = it->path().filename().string();
    std::error_code fec;
    if (it->is_directory(fec)) {
      // CMake's own programs (compiler checks), fetched dependencies, test trees.
      if (it.depth() >= kMaxDepth - 1 || name == "CMakeFiles" || name == "_deps" || name == "Testing" || name.starts_with('.')) {
        it.disable_recursion_pending();
      }
      continue;
    }
    if (name.ends_with("_tests") || name.ends_with("_integration") || base::contains(name, ".so") || name.ends_with(".o")) continue;
    if (!is_elf_program(it->path())) continue;
    found.push_back({.time = fs::last_write_time(it->path(), fec), .rel = base::rel_str(root, it->path())});
  }
  std::ranges::sort(found, [](const Found& a, const Found& b) { return a.time != b.time ? a.time > b.time : a.rel < b.rel; });
  std::vector<std::string> out;
  for (const auto& f : found) {
    if (out.size() >= max) break;
    out.push_back(f.rel);
  }
  return out;
}

std::string sole_program(const project::Schema& schema, const project::Config& cfg) {
  auto found = program_candidates(schema.root, cfg, 50);
  if (found.size() > 1) {  // the one named like the project
    std::erase_if(found, [&](const std::string& f) { return plain_name(fs::path(f).stem().string()) != plain_name(schema.project.name); });
  }
  // The path in the words of the system: cmd.exe takes "build/app.exe" for a switch (docs/adr/0046).
  return found.size() == 1 ? fs::path(found.front()).make_preferred().string() : std::string();
}

Result<std::string> adopt_sole_program(const project::Schema& schema, project::Config& cfg) {
  if (!cfg.run_command.empty() || run_target(schema, cfg).ok()) return std::string();
  const auto program = sole_program(schema, cfg);
  if (program.empty()) return program;
  if (auto w = project::write_config_value(schema.root, "project", "run_command", program); !w) return std::unexpected(w.error());
  cfg.run_command = program;
  return program;
}

std::string run_target_help(const RunTarget& target, const std::vector<std::string>& candidates) {
  std::string out = target.error + "\n";
  if (!candidates.empty()) {
    out += "programs in the build folder:\n";
    for (const auto& c : candidates) out += "  " + c + "\n";
  }
  out += fmt::format("karkas.toml:\n  [project]\n  run_command = \"{}\"\n", candidates.empty() ? "build/<program>" : candidates.front());
  return out;
}

}  // namespace kk::build
