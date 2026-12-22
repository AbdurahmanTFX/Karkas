#pragma once
// A small project written as text, with the facts and the units of its code (docs/adr/0095). Needs analysis.facts and
// analysis.units among the libraries of the test.
#include <doctest/doctest.h>

#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/analysis/cpp_facts.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/analysis/tags.hpp"
#include "kk/analysis/units.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

namespace kk::test {

class CodeProject {
 public:
  using Files = std::vector<std::pair<std::string, std::string>>;

  // Paths are under blocks/ ("io/api/io.hpp", "io/block.ksl"); words.ksl and project.ksl are of the root.
  explicit CodeProject(const Files& files, const std::string& project = "@project toy\nlang cpp\n") {
    write(dir_ / "project.ksl", project);
    for (const auto& [path, text] : files) set(path, text);
  }
  void set(const std::string& path, const std::string& text) { write(at(path), text); }
  void remove(const std::string& path) { fs::remove(at(path)); }
  void edit(const std::string& path, const std::string& from, const std::string& to) {
    auto text = read(at(path));
    const auto begin = text.find(from);
    REQUIRE_MESSAGE(begin != std::string::npos, path, " has no ", from);
    set(path, text.replace(begin, from.size(), to));
  }
  [[nodiscard]] const fs::path& path() const { return dir_.path(); }
  [[nodiscard]] project::Schema schema() const {
    auto s = project::load_schema(dir_.path());
    REQUIRE(s);
    for (const auto& i : s->issues) MESSAGE(i.str());
    return std::move(*s);
  }
  [[nodiscard]] static analysis::IndexFacts facts(const project::Schema& s) {
    analysis::IndexFacts out;
    out.files = analysis::collect_code_files(s);
    for (const auto& f : out.files) {
      const auto text = read(s.root / f.path);
      const auto* lang = project::language_of(f.path);
      if (lang == nullptr) continue;
      const bool shows = f.role == "api" || project::is_interface_file(f.path);
      if (lang->id == "cpp") out.facts[f.path] = analysis::analyze_cpp(text, shows);
      else if (auto t = analysis::analyze_tags(*lang, text, shows, f.path)) out.facts[f.path] = std::move(*t);
      else out.facts[f.path] = analysis::analyze_lexical(*lang, text, shows, f.path);
    }
    return out;
  }
  [[nodiscard]] analysis::UnitGraph units() const {
    const auto s = schema();
    return analysis::build_units(s, facts(s));
  }

 private:
  [[nodiscard]] fs::path at(const std::string& path) const { return dir_ / (path == "words.ksl" || path == "project.ksl" ? path : "blocks/" + path); }

  TempDir dir_{"code"};
};

}  // namespace kk::test
