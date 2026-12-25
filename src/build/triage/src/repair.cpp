#include "kk/build/repair.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <regex>
#include <set>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/runner.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/handed.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/notes.hpp"
#include "kk/project/page.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

// "unit: plays a cue (blocks/audio/tests/unit/a.cpp:10)" -> "audio: unit: plays a cue": its line moves with every edit.
std::string case_key(const std::string& block, const std::string& failure) {
  auto at = failure.ends_with(")") ? failure.rfind(" (") : std::string::npos;
  return block + ": " + failure.substr(0, at);
}

// The block whose folder holds the file an error line starts with, "" when none does.
std::string block_of_line(const project::Schema& s, std::string_view line) {
  std::string best;
  std::size_t longest = 0;
  for (const auto& b : s.blocks) {
    if (b.dir.empty() || b.dir.size() < longest || b.kind == project::BlockKind::Group) continue;
    if (line.starts_with(b.dir + "/")) {
      best = b.id;
      longest = b.dir.size();
    }
  }
  return best;
}

}  // namespace

Baseline baseline_of(const TestRun& run) {
  Baseline b;
  b.known = true;
  b.cut = run.cut;
  b.build_ok = run.build_ok || !run.cut.empty();
  b.ok = run.ok || !run.cut.empty();
  b.broken = {run.broken.begin(), run.broken.end()};
  for (const auto& t : run.blocks) {
    for (const auto& f : t.failures) b.failing.insert(case_key(t.block, f));
  }
  return b;
}

std::set<std::string> uses_of(const project::Schema& schema, const std::string& block) {
  std::set<std::string> out;
  std::vector<std::string> open = {block};
  const auto links = schema.links();
  while (!open.empty()) {
    auto id = std::move(open.back());
    open.pop_back();
    for (auto& n : project::allowed_api_blocks(schema, id, links)) {
      if (n != block && out.insert(n).second) open.push_back(std::move(n));
    }
  }
  return out;
}

std::set<std::string> written_before(const project::Schema& schema, const std::string& block) {
  auto out = uses_of(schema, block);
  const auto* b = schema.find(block);
  if (b == nullptr || !project::flat_blocks(schema.project)) return out;
  for (const auto& h : project::handed_data(schema, *b)) {
    const auto first = uses_of(schema, h.source);
    if (first.contains(block)) continue;  // it needs this block itself
    out.insert(h.source);
    out.insert(first.begin(), first.end());
  }
  return out;
}

std::string no_whole_test(const project::Schema& schema) {
  if (!project::flat_blocks(schema.project)) return {};
  const auto files = analysis::collect_code_files(schema);
  std::vector<std::pair<std::string, std::string>> tests;  // block and text
  for (const auto& f : files) {
    if (f.role == "test") tests.emplace_back(f.block, base::read_file(schema.root / f.path).value_or(""));
  }
  const auto links = schema.links();
  for (const auto& e : schema.blocks) {
    if (e.kind != project::BlockKind::Entry || e.external()) continue;
    std::map<std::string, std::vector<std::string>> parts;  // block -> the names of its code files
    for (const auto& l : links) {
      const auto* b = l.src_block == e.id ? schema.find(l.dst_block) : nullptr;
      if (b == nullptr || !b->has_code() || project::is_style_block(schema.project, *b, schema.root)) continue;
      for (const auto& f : files) {
        if (f.block == b->id && f.role != "test" && f.role != "mock") parts[b->id].push_back(fs::path(f.path).filename().string());
      }
    }
    if (parts.size() < 2) continue;
    std::vector<std::string> pages, starts;  // the files of the entry block: a test of two blocks without it starts nothing
    for (const auto& f : project::flat_block_files(schema, e)) {
      if (base::to_lower(f.extension().string()).starts_with(".htm")) pages.push_back(f.filename().string());
      else if (project::is_code_file(f)) starts.push_back(f.filename().string());
    }
    auto loads = [](const std::string& text, const std::string& file) {
      if (base::contains(text, file)) return true;
      // Python, Ruby ...: import hud, from blocks.hud import show
      const auto stem = fs::path(file).stem().string();
      for (const auto& line : base::split(text, '\n')) {
        const auto t = base::trim(line);
        if ((t.starts_with("import ") || t.starts_with("from ") || t.starts_with("require")) && base::contains(t, stem)) return true;
      }
      return false;
    };
    const bool whole = std::any_of(tests.begin(), tests.end(), [&](const auto& test) {
      const auto& [at, text] = test;
      if (std::any_of(pages.begin(), pages.end(), [&](const std::string& p) { return base::contains(text, p); })) return true;
      if (at != e.id && !at.empty() && std::none_of(starts.begin(), starts.end(), [&](const std::string& f) { return loads(text, f); })) return false;
      const auto named = std::count_if(parts.begin(), parts.end(), [&](const auto& p) {
        return std::any_of(p.second.begin(), p.second.end(), [&](const std::string& f) { return loads(text, f); });
      });
      return static_cast<std::size_t>(named) * 2 > parts.size();
    });
    if (whole) continue;
    std::vector<std::string> names;
    for (const auto& [id, own] : parts) names.push_back(id);
    return fmt::format("no test runs the program as a whole: every block is tested with stand-ins of the others, so what does not fit between them "
                       "stays unseen. Add one to {}/{}/unit/ that loads the real files of {}, starts the program, does what a user does and checks the "
                       "result; only what the machine lacks (a window, a canvas, sound) is replaced.",
                       e.dir, schema.project.dirs.tests, base::join(names, ", "));
  }
  return {};
}

std::string failure_line(const std::string& block, const std::string& failure) { return (block.empty() ? "" : block + ": ") + failure + " fails"; }

std::vector<Regression> regressions(const project::Schema& schema, const Baseline& before, const TestRun& now) {
  std::vector<Regression> out;
  if (!before.known) return out;
  auto seen_whole = [&](const std::string& block) {
    if (before.broken.contains(block)) return false;
    if (before.broken.empty()) return before.build_ok;  // a build that failed as a whole showed no block whole
    const auto uses = uses_of(schema, block);
    return std::none_of(before.broken.begin(), before.broken.end(), [&](const std::string& b) { return uses.contains(b); });
  };
  for (const auto& b : now.broken) {
    if (seen_whole(b)) out.push_back({b, b + " does not build any more"});
  }
  for (const auto& t : now.blocks) {
    if (t.failures.empty() || std::find(now.broken.begin(), now.broken.end(), t.block) != now.broken.end() || !seen_whole(t.block)) continue;
    for (const auto& f : t.failures) {
      if (!before.failing.contains(case_key(t.block, f))) out.push_back({t.block, failure_line(t.block, f)});
    }
  }
  if (!out.empty()) return out;
  if (!now.cut.empty()) {
    // It neither passed nor failed. What did not end before the work either is not its doing.
    if (before.cut.empty()) out.push_back({"", fmt::format("the {} not end any more: {}\n{}", now.build_ok ? "tests do" : "build does", now.cut, now.text)});
    return out;
  }
  // Nothing named: a project that does not configure, or tests that run as a whole (no C++).
  if (!now.build_ok && now.broken.empty() && before.build_ok) {
    out.push_back({"", "the project does not build any more: " + (now.build_summary.empty() ? std::string("no error was printed") : now.build_summary)});
  } else if (now.build_ok && !now.ok && now.blocks.empty() && (before.ok || now.alone)) {
    // The tests of the block alone: what failed before was somewhere among all tests.
    out.push_back({"", "the tests fail: " + now.text});
  }
  return out;
}

bool block_ok(const TestRun& run, const std::string& block) {
  if (!run.cut.empty()) return false;  // nobody knows
  if (std::find(run.broken.begin(), run.broken.end(), block) != run.broken.end()) return false;
  if (!run.build_ok && run.broken.empty()) return false;  // nothing was built
  return std::none_of(run.blocks.begin(), run.blocks.end(), [&](const BlockTests& t) { return t.block == block && !t.failures.empty(); });
}

bool made_progress(const std::vector<std::string>& was, const std::vector<std::string>& now) {
  static const std::regex place(R"(:\d+)");
  std::set<std::string> left;
  for (const auto& l : now) left.insert(std::regex_replace(l, place, ""));
  return std::any_of(was.begin(), was.end(), [&](const std::string& l) { return !left.contains(std::regex_replace(l, place, "")); });
}

std::vector<std::string> dependency_order(const project::Schema& schema, std::vector<std::string> blocks) {
  std::map<std::string, std::set<std::string>> uses;
  for (const auto& b : blocks) {
    if (!uses.contains(b)) uses[b] = written_before(schema, b);
  }
  std::vector<std::string> out;
  while (!blocks.empty()) {
    // The first block that waits for none of the others; two that use each other do not wait for one another.
    auto ready = std::find_if(blocks.begin(), blocks.end(), [&](const std::string& b) {
      return std::none_of(blocks.begin(), blocks.end(), [&](const std::string& other) {
        return other != b && uses[b].contains(other) && !uses[other].contains(b);
      });
    });
    if (ready == blocks.end()) ready = blocks.begin();
    out.push_back(*ready);
    blocks.erase(ready);
  }
  return out;
}

std::string errors_by_block(const project::Schema& schema, const TestRun& run, std::size_t max_lines) {
  std::map<std::string, std::vector<std::string>> by_block;
  std::vector<std::string> other;
  for (const auto& line : run.errors) {
    auto b = block_of_line(schema, line);
    (b.empty() ? other : by_block[b]).push_back(line);
  }
  std::vector<std::string> ids;
  for (const auto& [id, _] : by_block) ids.push_back(id);
  ids = dependency_order(schema, std::move(ids));
  // Every group gets its share; what a short one leaves goes to the others.
  std::vector<std::pair<std::string, const std::vector<std::string>*>> groups;
  for (const auto& id : ids) groups.emplace_back(id, &by_block[id]);
  if (!other.empty()) groups.emplace_back("", &other);
  std::vector<std::size_t> share(groups.size(), 0);
  for (std::size_t left = max_lines, round = 1; left > 0 && round > 0;) {
    round = 0;
    for (std::size_t i = 0; i < groups.size() && left > 0; ++i) {
      if (share[i] == groups[i].second->size()) continue;
      ++share[i];
      --left;
      ++round;
    }
  }
  std::string out;
  for (std::size_t i = 0; i < groups.size(); ++i) {
    const auto& [id, lines] = groups[i];
    out += id.empty() ? std::string("== no block's file (linker, CMake)\n") : fmt::format("== {} ({} error(s))\n", id, lines->size());
    for (std::size_t k = 0; k < share[i]; ++k) {  // a line of templates can be pages long
      const auto& l = (*lines)[k];
      out += l.size() <= 240 ? l + "\n" : base::truncate_utf8(l, 237) + "...\n";
    }
    if (share[i] < lines->size()) out += fmt::format("... {} more\n", lines->size() - share[i]);
  }
  return out;
}

BuildAsk build_ask(std::string_view text) {
  // Words of the text, case folded; a Latin letter typed inside a Cyrillic word counts as its look-alike ("cборка").
  static const std::vector<std::pair<std::string, std::string>> kLookAlikes = {
      {"a", "а"}, {"c", "с"}, {"e", "е"}, {"o", "о"}, {"p", "р"}, {"x", "х"}, {"k", "к"}, {"y", "у"}, {"b", "в"}, {"m", "м"}, {"t", "т"}, {"h", "н"}};
  std::string folded = project::fold_title(text);
  for (auto& c : folded) {
    const auto u = static_cast<unsigned char>(c);
    if (u < 0x80 && !(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9')) c = ' ';
  }
  // Stems of the words for a build.
  static const std::vector<std::string> kBuild = {"сборк", "собер", "собир", "собра", "билд", "компил", "скомпил", "линков", "слинк",
                                                  "build", "built", "compil", "cmake", "linker"};
  // Words that say nothing of their own next to them.
  static const std::set<std::string> kPlain = {
      "проект", "проекта", "проекту", "проекте", "игра", "игру", "игры", "игре", "программа", "программу", "программы", "приложение", "код", "кода",
      "и", "или", "а", "но", "не", "да", "же", "бы", "ли", "то", "так", "как", "все", "весь", "всю", "всего", "всех", "пока", "что", "чтобы", "чтоб",
      "он", "она", "оно", "они", "ее", "его", "их", "это", "эту", "этот", "до", "с", "со", "в", "во", "на", "по", "из", "за", "к", "для", "без",
      "снова", "заново", "опять", "теперь", "сейчас", "уже", "еще", "пожалуйста", "нужно", "надо", "можно", "сделай", "сделать", "исправь",
      "исправить", "исправляй", "почини", "починить", "чини", "устрани", "устранить", "убери", "доведи", "довести", "ошибка", "ошибки", "ошибку",
      "ошибок", "ошибками", "падает", "падают", "ломается", "сломана", "сломалась", "удается", "удалась", "получается", "работает", "работала",
      "проходит", "проходила", "прошла", "запуск", "запуска", "запусти", "запустить", "запускается", "запускалась", "подготовь", "подготовить",
      "полный", "полной", "полная", "полную", "полностью", "целиком", "успешно", "успешной", "тесты", "тестов", "проверь", "проверить",
      "a", "an", "the", "project", "game", "app", "application", "program", "code", "it", "its", "this", "that", "these", "is", "are", "be", "so",
      "until", "till", "and", "or", "then", "to", "of", "for", "with", "without", "in", "on", "all", "any", "every", "whole", "full", "fully", "now",
      "again", "please", "fix", "fixes", "fixed", "repair", "error", "errors", "failure", "failures", "failing", "fails", "fail", "failed", "broken",
      "does", "doesn", "do", "don", "t", "not", "no", "s", "make", "makes", "get", "run", "runs", "start", "starts", "work", "works", "working", "pass",
      "passes", "tests", "test", "prepare", "clean", "successfully", "can", "cannot", "won", "up", "ready", "i", "me", "my", "you", "need", "want"};
  bool builds = false;
  bool other = false;
  for (auto word : base::split_ws(folded)) {
    const bool cyrillic = std::any_of(word.begin(), word.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
    if (cyrillic) {
      for (const auto& [latin, letter] : kLookAlikes) word = base::replace_all(std::move(word), latin, letter);
    }
    word = base::replace_all(std::move(word), "ё", "е");
    if (std::any_of(kBuild.begin(), kBuild.end(), [&](const std::string& stem) { return word.starts_with(stem); })) {
      builds = true;
    } else if (!kPlain.contains(word)) {
      other = true;
    }
  }
  return !builds ? BuildAsk::No : other ? BuildAsk::Also : BuildAsk::Only;
}

// --- repairs without a model (docs/adr/0088) -----------------------------------------------------------------

namespace {

// The header of a name of the C++ standard library, "" when it is not in the list.
std::string std_header(const std::string& name, bool in_std) {
  static const std::map<std::string, std::vector<std::string>> kStd = {
      {"algorithm", {"sort", "stable_sort", "find", "find_if", "find_if_not", "any_of", "all_of", "none_of", "count", "count_if", "copy", "copy_if", "fill", "transform",
                     "max", "min", "clamp", "max_element", "min_element", "reverse", "remove_if", "unique", "lower_bound", "upper_bound", "replace", "for_each", "equal", "rotate", "generate"}},
      {"array", {"array", "to_array"}},
      {"atomic", {"atomic", "atomic_bool", "memory_order_relaxed"}},
      {"chrono", {"chrono"}},
      {"cmath", {"sqrt", "pow", "floor", "ceil", "round", "lround", "fabs", "abs", "sin", "cos", "tan", "atan2", "hypot", "fmod", "isnan", "isfinite", "exp", "log", "lerp"}},
      {"cstddef", {"size_t", "byte", "ptrdiff_t"}},
      {"cstdint", {"int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "uintptr_t", "intptr_t"}},
      {"cstring", {"memcpy", "memset", "memmove", "memcmp", "strlen", "strcmp", "strncmp"}},
      {"deque", {"deque"}},
      {"expected", {"expected", "unexpected"}},
      {"filesystem", {"filesystem"}},
      {"fstream", {"ifstream", "ofstream", "fstream"}},
      {"functional", {"function", "bind", "hash", "greater", "less", "reference_wrapper"}},
      {"iomanip", {"setw", "setprecision", "setfill"}},
      {"iostream", {"cout", "cerr", "cin", "endl"}},
      {"iterator", {"back_inserter", "inserter", "next", "prev", "distance", "advance"}},
      {"limits", {"numeric_limits"}},
      {"map", {"map", "multimap"}},
      {"memory", {"unique_ptr", "shared_ptr", "weak_ptr", "make_unique", "make_shared"}},
      {"mutex", {"mutex", "lock_guard", "unique_lock", "scoped_lock"}},
      {"numbers", {"numbers"}},
      {"numeric", {"accumulate", "iota", "gcd", "midpoint"}},
      {"optional", {"optional", "nullopt", "make_optional"}},
      {"queue", {"queue", "priority_queue"}},
      {"random", {"mt19937", "random_device", "uniform_int_distribution", "uniform_real_distribution", "normal_distribution"}},
      {"set", {"set", "multiset"}},
      {"span", {"span"}},
      {"sstream", {"stringstream", "ostringstream", "istringstream"}},
      {"stdexcept", {"runtime_error", "logic_error", "invalid_argument", "out_of_range"}},
      {"string", {"string", "to_string", "stoi", "stof", "stod", "getline"}},
      {"string_view", {"string_view"}},
      {"thread", {"thread", "jthread", "this_thread"}},
      {"tuple", {"tuple", "tie", "make_tuple"}},
      {"unordered_map", {"unordered_map"}},
      {"unordered_set", {"unordered_set"}},
      {"utility", {"pair", "move", "swap", "exchange", "make_pair", "forward"}},
      {"variant", {"variant", "visit", "monostate", "holds_alternative", "get_if"}},
      {"vector", {"vector"}},
  };
  // Without std:: a name may be the project's own: only those of C.
  static const std::map<std::string, std::vector<std::string>> kC = {
      {"cassert", {"assert"}},
      {"cstdint", {"int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "uintptr_t", "intptr_t"}},
      {"cstddef", {"size_t", "ptrdiff_t"}},
      {"cstdio", {"printf", "fprintf", "snprintf", "puts", "fopen", "fclose", "stderr", "stdout", "FILE"}},
      {"cstdlib", {"getenv", "malloc", "free", "EXIT_SUCCESS", "EXIT_FAILURE"}},
      {"cstring", {"memcpy", "memset", "memmove", "memcmp", "strlen", "strcmp", "strncmp"}},
      {"climits", {"INT_MAX", "INT_MIN", "UINT_MAX"}},
      {"cfloat", {"FLT_MAX", "FLT_EPSILON", "DBL_MAX"}},
  };
  for (const auto& [header, names] : in_std ? kStd : kC) {
    if (std::find(names.begin(), names.end(), name) != names.end()) return header;
  }
  return {};
}

// "blocks/a/impl/a.cpp:3:6: error: 'vector' in namespace 'std' does not name ..." -> the file and the header it lacks.
std::pair<std::string, std::string> lacks_header(std::string line) {
  for (const char* quote : {"‘", "’"}) line = base::replace_all(std::move(line), quote, "'");
  static const std::regex at(R"(^([^:\n]+):\d+:(?:\d+:)?\s*(?:fatal )?error:\s*(.*))");
  static const std::regex member(R"('(?:std::)?(\w+)' (?:in namespace 'std' does not name|is not a member of 'std'|was not declared in namespace 'std')|no (?:member|type|template) named '(\w+)' in namespace 'std')");
  static const std::regex bare(R"('(\w+)' was not declared in this scope|use of undeclared identifier '(\w+)'|'(\w+)' does not name a type|unknown type name '(\w+)')");
  std::smatch m;
  if (!std::regex_search(line, m, at)) return {};
  const std::string file = m[1].str();
  const std::string what = m[2].str();
  auto first = [](const std::smatch& x) {
    for (std::size_t i = 1; i < x.size(); ++i) {
      if (x[i].matched) return x[i].str();
    }
    return std::string();
  };
  std::smatch n;
  if (std::regex_search(what, n, member)) return {file, std_header(first(n), true)};
  if (std::regex_search(what, n, bare)) return {file, std_header(first(n), false)};
  return {};
}

// Puts the headers after the includes at the top of the file; those it has already are left out. Returns what was added.
std::vector<std::string> add_headers(const fs::path& file, const std::set<std::string>& headers) {
  auto text = base::read_file(file);
  if (!text) return {};
  std::vector<std::string> added;
  std::string lines;
  for (const auto& h : headers) {
    if (base::contains(*text, "#include <" + h + ">")) continue;
    added.push_back("#include <" + h + ">");
    lines += added.back() + "\n";
  }
  if (added.empty()) return {};
  std::size_t at = 0;     // after the last include before the code
  for (std::size_t from = 0; from < text->size();) {
    const auto end = std::min(text->find('\n', from), text->size() - 1) + 1;
    const auto line = base::trim(std::string_view(*text).substr(from, end - from));
    if (line.starts_with("#include") || line.starts_with("#pragma once")) {
      at = end;
    } else if (!line.empty() && !line.starts_with("//") && !line.starts_with("#") && !line.starts_with("/*") && !line.starts_with("*")) {
      break;
    }
    from = end;
  }
  if (at > 0 && (*text)[at - 1] != '\n') lines = "\n" + lines;
  text->insert(at, lines);
  if (!base::write_file(file, *text)) return {};
  return added;
}

// The files of the project's blocks by name, without tests and mocks.
std::map<std::string, std::vector<std::string>> files_by_name(const project::Schema& schema) {
  std::map<std::string, std::vector<std::string>> out;
  const auto& dirs = schema.project.dirs;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(schema.blocks_root(), fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    const auto name = it->path().filename().string();
    if (it->is_directory(ec)) {
      if (name.starts_with(".") || name == dirs.tests || name == dirs.mocks || name == "node_modules" || project::is_build_dir(it->path())) it.disable_recursion_pending();
      continue;
    }
    out[name].push_back(base::rel_str(schema.root, it->path()));
  }
  return out;
}

}  // namespace

std::vector<std::string> fix_simple(const project::Schema& schema, const TestRun& run) {
  std::vector<std::string> out;
  const auto files = analysis::collect_code_files(schema);

  // Includes the compiler missed.
  std::map<std::string, std::set<std::string>> lacks;
  for (const auto& e : run.errors) {
    if (auto [file, header] = lacks_header(e); !header.empty()) lacks[file].insert(header);
  }
  for (const auto& [path, headers] : lacks) {
    const auto f = std::find_if(files.begin(), files.end(), [&, &p = path](const analysis::CodeFile& x) { return x.path == p; });
    if (f == files.end() || (f->role != "impl" && f->role != "test")) continue;
    if (auto text = base::read_file(schema.root / path); !text || base::contains(*text, "karkas:generated")) continue;
    for (const auto& line : add_headers(schema.root / path, headers)) out.push_back(path + ": " + line);
  }

  // Pages that name a file which lies elsewhere.
  std::map<std::string, std::vector<std::string>> by_name;
  for (const auto& f : files) {
    if (!project::is_html_file(f.path) || f.role == "test" || f.role == "mock") continue;
    auto text = base::read_file(schema.root / f.path);
    if (!text) continue;
    bool changed = false;
    for (const auto& r : project::page_refs(*text)) {
      const auto names = project::page_ref_file(f.path, r.target);
      std::error_code ec;
      if (names.empty() || fs::exists(schema.root / names, ec)) continue;
      if (by_name.empty()) by_name = files_by_name(schema);
      const auto found = by_name.find(fs::path(names).filename().string());
      if (found == by_name.end() || found->second.size() != 1) continue;  // none, or a choice that is not the program's
      const auto to = fs::path(found->second.front()).lexically_relative(fs::path(f.path).parent_path()).generic_string();
      // Only as the value of an attribute, from the line of the tag on.
      std::size_t from = 0;
      for (int line = 1; line < r.line && from != std::string::npos; ++line) from = text->find('\n', from) + 1;
      for (const char quote : {'"', '\''}) {
        const auto was = quote + r.target + quote;
        const auto at = text->find(was, from);
        if (at == std::string::npos) continue;
        text->replace(at, was.size(), quote + to + quote);
        out.push_back(fmt::format("{}: {} -> {}", f.path, r.target, to));
        changed = true;
        break;
      }
    }
    if (changed) (void)base::write_file(schema.root / f.path, *text);
  }
  return out;
}

}  // namespace kk::build
