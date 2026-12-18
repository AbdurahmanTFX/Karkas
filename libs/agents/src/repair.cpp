#include "kk/agents/repair.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <map>
#include <regex>

#include "kk/code/analyzer.hpp"
#include "kk/core/notes.hpp"
#include "kk/core/text.hpp"

namespace kk::agents {

namespace {

// "unit: plays a cue (blocks/audio/tests/unit/a.cpp:10)" -> "audio: unit: plays a cue": its line moves with every edit.
std::string case_key(const std::string& block, const std::string& failure) {
  auto at = failure.ends_with(")") ? failure.rfind(" (") : std::string::npos;
  return block + ": " + failure.substr(0, at);
}

// The block whose folder holds the file an error line starts with, "" when none does.
std::string block_of_line(const core::Schema& s, std::string_view line) {
  std::string best;
  std::size_t longest = 0;
  for (const auto& b : s.blocks) {
    if (b.dir.empty() || b.dir.size() < longest || b.kind == core::BlockKind::Group) continue;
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
  b.build_ok = run.build_ok;
  b.ok = run.ok;
  b.broken = {run.broken.begin(), run.broken.end()};
  for (const auto& t : run.blocks) {
    for (const auto& f : t.failures) b.failing.insert(case_key(t.block, f));
  }
  return b;
}

std::set<std::string> uses_of(const core::Schema& schema, const std::string& block) {
  std::set<std::string> out;
  std::vector<std::string> open = {block};
  const auto links = schema.links();
  while (!open.empty()) {
    auto id = std::move(open.back());
    open.pop_back();
    for (auto& n : code::allowed_api_blocks(schema, id, links)) {
      if (n != block && out.insert(n).second) open.push_back(std::move(n));
    }
  }
  return out;
}

std::vector<Regression> regressions(const core::Schema& schema, const Baseline& before, const TestRun& now) {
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
      if (!before.failing.contains(case_key(t.block, f))) out.push_back({t.block, t.block + ": " + f + " fails"});
    }
  }
  if (!out.empty()) return out;
  // Nothing named: a project that does not configure, or tests that run as a whole (no C++).
  if (!now.build_ok && now.broken.empty() && before.build_ok) {
    out.push_back({"", "the project does not build any more: " + (now.build_summary.empty() ? std::string("no error was printed") : now.build_summary)});
  } else if (now.build_ok && !now.ok && now.blocks.empty() && before.ok) {
    out.push_back({"", "the tests fail: " + now.text});
  }
  return out;
}

bool block_ok(const TestRun& run, const std::string& block) {
  if (std::find(run.broken.begin(), run.broken.end(), block) != run.broken.end()) return false;
  if (!run.build_ok && run.broken.empty()) return false;  // nothing was built
  return std::none_of(run.blocks.begin(), run.blocks.end(), [&](const runner::BlockTests& t) { return t.block == block && !t.failures.empty(); });
}

bool made_progress(const std::vector<std::string>& was, const std::vector<std::string>& now) {
  static const std::regex place(R"(:\d+)");
  std::set<std::string> left;
  for (const auto& l : now) left.insert(std::regex_replace(l, place, ""));
  return std::any_of(was.begin(), was.end(), [&](const std::string& l) { return !left.contains(std::regex_replace(l, place, "")); });
}

std::vector<std::string> dependency_order(const core::Schema& schema, std::vector<std::string> blocks) {
  std::map<std::string, std::set<std::string>> uses;
  for (const auto& b : blocks) {
    if (!uses.contains(b)) uses[b] = uses_of(schema, b);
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

std::string errors_by_block(const core::Schema& schema, const TestRun& run, std::size_t max_lines) {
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
      out += l.size() <= 240 ? l + "\n" : core::truncate_utf8(l, 237) + "...\n";
    }
    if (share[i] < lines->size()) out += fmt::format("... {} more\n", lines->size() - share[i]);
  }
  return out;
}

BuildAsk build_ask(std::string_view text) {
  // Words of the text, case folded; a Latin letter typed inside a Cyrillic word counts as its look-alike ("cборка").
  static const std::vector<std::pair<std::string, std::string>> kLookAlikes = {
      {"a", "а"}, {"c", "с"}, {"e", "е"}, {"o", "о"}, {"p", "р"}, {"x", "х"}, {"k", "к"}, {"y", "у"}, {"b", "в"}, {"m", "м"}, {"t", "т"}, {"h", "н"}};
  std::string folded = core::fold_title(text);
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
  for (auto word : core::split_ws(folded)) {
    const bool cyrillic = std::any_of(word.begin(), word.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
    if (cyrillic) {
      for (const auto& [latin, letter] : kLookAlikes) word = core::replace_all(std::move(word), latin, letter);
    }
    word = core::replace_all(std::move(word), "ё", "е");
    if (std::any_of(kBuild.begin(), kBuild.end(), [&](const std::string& stem) { return word.starts_with(stem); })) {
      builds = true;
    } else if (!kPlain.contains(word)) {
      other = true;
    }
  }
  return !builds ? BuildAsk::No : other ? BuildAsk::Also : BuildAsk::Only;
}

}  // namespace kk::agents
