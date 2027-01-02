#include "own_build.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <regex>
#include <string_view>
#include <utility>

#include "compile_commands.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"

namespace kk::build {

namespace {

// The source of an object file, from the project root: "source/CMakeFiles/game.dir/ui/a.cpp.o" -> "source/ui/a.cpp"; "" for another output.
std::string source_of(std::string_view object) {
  const auto at = object.find("CMakeFiles/");
  const auto dir = object.find(".dir/", at == std::string_view::npos ? 0 : at);
  if (at == std::string_view::npos || dir == std::string_view::npos) return {};
  auto rest = std::string(object.substr(dir + 5));
  for (std::string_view ext : {".obj", ".o"}) {
    if (rest.ends_with(ext)) {
      rest.resize(rest.size() - ext.size());
      break;
    }
  }
  std::string out(object.substr(0, at));
  for (const auto& part : base::split(rest, '/')) out += (part == "__" ? ".." : part) + "/";  // CMake writes a folder above so
  if (!out.empty()) out.pop_back();
  return fs::path(out).lexically_normal().generic_string();
}

// The name a linker misses or has twice, with the type or namespace it is in: "undefined reference to `game::Cat::reset(State&)'" -> Cat, reset.
std::vector<std::string> linker_name(const std::string& line) {
  static const std::regex what(R"((?:undefined reference to|undefined symbol:|multiple definition of)\s*[`'"]?([^'"]+))");
  std::smatch m;
  if (!std::regex_search(line, m, what)) return {};
  std::string name = m[1];
  name = name.substr(0, name.find('('));
  static const std::regex last(R"((?:([A-Za-z_]\w*)::)?~?([A-Za-z_]\w*)\s*$)");
  if (!std::regex_search(name, m, last)) return {};
  return m[1].matched ? std::vector<std::string>{m[1], m[2]} : std::vector<std::string>{m[2]};
}

bool has_word(const std::string& text, const std::string& word) {
  const auto part = [](char c) { return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
  for (auto at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
    const auto end = at + word.size();
    if ((at == 0 || !part(text[at - 1])) && (end == text.size() || !part(text[end]))) return true;
  }
  return false;
}

bool is_c(const fs::path& p) { return p.extension() == ".c"; }

// What a file includes, as it is written there.
std::vector<std::string> includes_of(const std::string& text) {
  std::vector<std::string> out;
  for (auto at = text.find("#include"); at != std::string::npos; at = text.find("#include", at + 1)) {
    const auto line = text.substr(at, text.find('\n', at) - at);
    const auto from = line.find_first_of("\"<");
    const auto to = line.find_last_of("\">");
    if (from != std::string::npos && to > from + 1) out.push_back(line.substr(from + 1, to - from - 1));
  }
  return out;
}

// How the build compiles each file: by its own command, or by that of a file which CMake wrote to take several in one (a unity build).
struct Built {
  const CompileCommand* command;
  fs::path file;  // the one the command names
};
std::map<fs::path, Built> built_files(const CompileCommands& commands, const fs::path& build_dir) {
  std::map<fs::path, Built> out;
  for (const auto& [file, command] : commands) {
    out.try_emplace(file, Built{&command, file});
    if (build_dir.empty() || base::rel_str(build_dir, file).starts_with("..")) continue;
    for (const auto& inner : includes_of(base::read_file(file).value_or(""))) {
      if (fs::path(inner).is_absolute()) out.try_emplace(base::normalize(inner), Built{&command, file});
    }
  }
  return out;
}

}  // namespace

OwnBuild::OwnBuild(const project::Schema& schema, const std::vector<analysis::CodeFile>& files, Compiled compiled, Patience patience)
    : schema_(schema), files_(files), compiled_(std::move(compiled)), patience_(std::move(patience)) {}

std::string OwnBuild::owner(const std::string& named) const {
  std::string_view inside = named;
  while (inside.starts_with("../") || inside.starts_with("./")) inside.remove_prefix(inside.find('/') + 1);  // from a build tree
  const std::string file(inside);
  if (file.empty()) return {};
  std::string by_name;
  int names = 0;
  for (const auto& f : files_) {
    if (f.path == file) return f.block;
    if (fs::path(f.path).filename() == file) by_name = f.block, ++names;
  }
  if (names == 1) return by_name;
  std::string best;
  std::size_t longest = 0;
  for (const auto& b : schema_.blocks) {
    if (!b.has_code() || b.external() || b.dir.size() < longest || !file.starts_with(b.dir + "/")) continue;
    best = b.id;
    longest = b.dir.size();
  }
  return best;
}

std::set<std::string> OwnBuild::named(const BuildResult& build) const {
  std::set<std::string> out;
  const auto add = [&](std::string block) {
    if (!block.empty()) out.insert(std::move(block));
  };
  for (const auto& f : build.failed) add(owner(source_of(f)));
  for (auto line : build.errors) {
    const auto name = linker_name(line);
    // "/usr/bin/ld: src/a.cpp:3:(.text+0x5): undefined reference to `f()'": the file is the one that uses it.
    if (const auto ld = line.find("ld: "); !name.empty() && ld != std::string::npos && ld < line.find(' ')) line = line.substr(ld + 4);
    if (!name.empty() || base::contains(line, "error")) add(owner(line.substr(0, line.find(':'))));
    if (name.empty()) continue;
    for (const auto& f : files_) {
      if (f.role != "api" || out.contains(f.block)) continue;
      const auto text = base::read_file(schema_.root / f.path).value_or("");
      if (std::ranges::all_of(name, [&](const std::string& part) { return has_word(text, part); })) add(f.block);
    }
  }
  return out;
}

std::vector<std::string> OwnBuild::sources_of(const std::string& block) const {
  std::vector<std::string> out;
  for (const auto& f : files_) {
    if (f.block != block || f.role != "impl" || f.skeleton || project::is_interface_file(f.path)) continue;
    if (const auto* lang = project::language_of(f.path); lang != nullptr && lang->id == "cpp") out.push_back(f.path);
  }
  return out;
}

bool OwnBuild::included(const std::string& file) const {
  const auto name = fs::path(file).filename().string();
  return std::ranges::any_of(files_, [&](const analysis::CodeFile& f) {
    if (f.path == file) return false;
    return std::ranges::any_of(includes_of(base::read_file(schema_.root / f.path).value_or("")), [&](const std::string& i) { return fs::path(i).filename() == name; });
  });
}

Result<OwnBuild::Alone> OwnBuild::compile(const std::vector<std::string>& blocks, bool after_failure) const {
  Alone out;
  const auto root = base::normalize(schema_.root);
  const auto compiled = built_files(compiled_.commands, compiled_.tree.empty() ? fs::path() : base::normalize(compiled_.tree));
  const auto to_tell = [&](const std::string& id) {
    return blocks.empty() || std::ranges::any_of(blocks, [&](const std::string& over) { return project::Schema::is_under(over, id); });
  };
  // A build that names no file of the project says nothing about it.
  const bool says = !compiled_.objects.empty() || std::ranges::any_of(compiled, [&](const auto& c) { return !base::rel_str(root, c.first).starts_with(".."); });
  const auto run = [&](const std::string& id, std::vector<std::string> argv, const fs::path& dir) -> VoidResult {
    const auto r = base::run(patient(std::move(argv), dir, patience_));
    if (!r) return std::unexpected(r.error());
    if (!r->cut.empty()) out.cut = r->cut;
    out.log += r->output;
    if (!r->ok()) out.broken.insert(id);
    return {};
  };
  for (const auto& b : schema_.blocks) {
    if (!b.has_code()) continue;
    const bool asked = std::ranges::contains(blocks, b.id);
    std::vector<std::pair<std::string, const Built*>> built;
    std::vector<std::string> left_out;
    for (const auto& f : sources_of(b.id)) {
      const auto it = compiled.find(root / f);
      if (it != compiled.end() || compiled_.objects.contains(f)) built.emplace_back(f, it != compiled.end() ? &it->second : nullptr);
      else if (!b.external() && !included(f)) left_out.push_back(f);  // a file of an imported block Karkas adds to the build itself (ADR 0030)
    }
    // A file beside others that are compiled may be for another system; a block of which nothing is compiled was forgotten.
    const bool nowhere = built.empty() && !left_out.empty();
    const bool outside = nowhere && says && compiled_.all;
    if (nowhere && !outside && to_tell(b.id)) out.unknown.insert(b.id);
    if (outside) {
      out.outside.insert(b.id);
      if (to_tell(b.id)) out.to_tell.insert(b.id);
    }
    if (!asked) continue;
    bool looked = false;
    for (const auto& [f, by] : after_failure ? built : decltype(built)()) {
      if (by == nullptr || by->command->argv.empty()) continue;
      auto argv = by->file == root / f ? syntax_only(by->command->argv) : syntax_only_like(*by->command, by->file, root / f, {});
      if (auto r = run(b.id, std::move(argv), by->command->dir); !r) return std::unexpected(r.error());
      looked = true;
    }
    if (outside) {
      std::vector<fs::path> includes;
      // The headers of its links, and those these include in turn.
      std::vector<std::string> seen = {b.id};
      for (std::size_t i = 0; i < seen.size(); ++i) {
        for (auto& to : project::allowed_api_blocks(schema_, std::string(seen[i]))) {
          if (!std::ranges::contains(seen, to)) seen.push_back(std::move(to));
        }
      }
      for (const auto& f : files_) {
        const auto dir = root / fs::path(f.path).parent_path();
        if (f.role == "api" && std::ranges::contains(seen, f.block) && !std::ranges::contains(includes, dir)) includes.push_back(dir);
      }
      for (const auto& f : left_out) {
        // By the command of the file of the project that lies nearest.
        const Built* like = nullptr;
        std::ptrdiff_t most = -1;
        for (const auto& [file, by] : compiled) {
          const auto rel = base::rel_str(root, file);
          if (rel.starts_with("..") || is_c(file) != is_c(f) || by.command->argv.empty()) continue;
          const auto same = std::distance(rel.begin(), std::ranges::mismatch(rel, f).in1);
          if (same > most) most = same, like = &by;
        }
        if (like == nullptr) continue;
        if (auto r = run(b.id, syntax_only_like(*like->command, like->file, root / f, includes), like->command->dir); !r) return std::unexpected(r.error());
        looked = true;
      }
    }
    if (looked && !out.broken.contains(b.id)) out.ok.insert(b.id);
    if (!out.cut.empty()) break;
  }
  return out;
}

}  // namespace kk::build
