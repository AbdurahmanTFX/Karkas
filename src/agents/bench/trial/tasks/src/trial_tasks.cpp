#include "kk/agents/trial_tasks.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/base/error.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/history.hpp"
#include "kk/project/project_files.hpp"

namespace kk::agents {

namespace fs = std::filesystem;

namespace {

constexpr int kMostCommits = 2000;
constexpr std::size_t kFewWords = 4;      // of a description nobody can work from
constexpr std::size_t kShortName = 4;     // letters: a name as short as this is a word like any other
constexpr char kCommit = '\x1e', kField = '\x1f';

const std::set<std::string> kTestFolders = {"test", "tests", "testing", "unittest", "unittests", "unit_tests", "spec", "specs", "__tests__", "testdata", "test_data"};
// The first word of a description that is no task: nothing the program does changes.
const std::set<std::string> kNoTask = {"refactor", "refactoring", "rename", "reformat", "format", "formatting", "cleanup", "clean", "simplify", "move", "bump", "release",
                                       "version", "typo", "typos", "doc", "docs", "documentation", "style", "chore", "ci", "build", "test", "tests", "merge", "minor", "nit",
                                       "nits", "cosmetic", "whitespace", "comment", "comments", "lint", "wip", "changelog", "readme", "copyright", "license", "deps"};
const std::set<std::string> kRepair = {"fix", "fixes", "fixed", "bug", "bugfix", "crash", "crashes", "leak", "leaks", "wrong", "wrongly", "incorrect", "incorrectly", "overflow",
                                       "regression", "race", "deadlock", "hang", "hangs", "broken", "corrupted", "corruption", "segfault", "repair", "correct"};
const std::set<std::string> kAdd = {"add", "adds", "added", "support", "supports", "introduce", "introduces", "implement", "implements", "new", "allow", "allows", "enable", "provide", "feat", "feature"};

struct Message {
  std::string text;                 // the title and what stands below it
  std::vector<std::string> files;   // all the commit changed
};

bool is_test(const std::string& path) {
  const fs::path p(path);
  for (const auto& part : p.parent_path()) {
    if (kTestFolders.contains(base::to_lower(part.string()))) return true;
  }
  return project::is_test_source(p);
}

// What a commit says and every file it changed, code or not.
Result<std::map<std::string, Message>> messages_of(const TrialPlan& plan, const std::string& range) {
  base::RunOptions o;
  o.argv = {"git", "-c", "core.quotePath=false", "log", "--no-merges", "--no-color", "--name-only", "--relative", "--format=%x1e%H%x1f%B%x1f", "-n", std::to_string(kMostCommits), range, "--"};
  o.cwd = plan.repository;
  o.errors_apart = true;  // what git says to its user is no part of the answer
  o.max_output = std::size_t{64} << 20;
  o.timeout = std::chrono::minutes(5);
  const auto r = base::run(o);
  if (!r) return std::unexpected(r.error());
  if (!r->ok()) return fail("git", "git log: " + base::truncate_utf8(base::trim(r->complaint()), 400));
  std::map<std::string, Message> out;
  for (std::string_view rest = r->output; !rest.empty();) {
    const auto start = rest.find(kCommit);
    if (start == std::string_view::npos) break;
    rest.remove_prefix(start + 1);
    const auto one = rest.substr(0, rest.find(kCommit));
    const auto a = one.find(kField), b = one.find(kField, a == std::string_view::npos ? a : a + 1);
    if (b == std::string_view::npos) continue;
    auto& m = out[std::string(one.substr(0, a))];
    m.text = std::string(base::trim(one.substr(a + 1, b - a - 1)));
    m.files = base::split(one.substr(b + 1), '\n');
  }
  return out;
}

std::vector<std::string> words_in(std::string_view text) {
  std::vector<std::string> out;
  std::string word;
  for (const char c : text) {
    if (std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_') {
      word.push_back(c);
    } else if (!word.empty()) {
      out.push_back(std::move(word));
      word.clear();
    }
  }
  if (!word.empty()) out.push_back(std::move(word));
  return out;
}

// "fix(parser)!: read" -> "fix"; "[lib] Fix read" -> "fix"; "lib: rename it" -> "rename".
std::string leading(const std::string& title) {
  std::string_view t = title;
  if (t.starts_with('[')) t.remove_prefix(std::min(t.size(), t.find(']') == std::string_view::npos ? 0 : t.find(']') + 1));
  const auto words = words_in(t);
  if (words.empty()) return {};
  const auto first = base::to_lower(words[0]);
  if (kNoTask.contains(first) || kRepair.contains(first) || kAdd.contains(first)) return first;
  const auto colon = t.find(": ");
  if (colon == std::string_view::npos || base::contains(base::trim(t.substr(0, colon)), " ")) return first;
  const auto after = words_in(t.substr(colon + 2));
  return after.empty() ? first : base::to_lower(after[0]);
}

std::string kind_of(const std::string& title) {
  for (const auto& w : words_in(title)) {
    const auto word = base::to_lower(w);
    if (kRepair.contains(word)) return "repair";
    if (kAdd.contains(word)) return "add";
  }
  return "change";
}

// The description without who signed it and where it was discussed.
std::string text_of(const std::string& message) {
  std::string out;
  for (std::size_t from = 0; from <= message.size();) {
    const auto to = std::min(message.find('\n', from), message.size());
    const auto line = base::trim(std::string_view(message).substr(from, to - from));
    from = to + 1;
    const auto lower = base::to_lower(line);
    const auto colon = lower.find(": ");
    const bool trailer = colon != std::string::npos && (lower.substr(0, colon).ends_with("-by") || lower.starts_with("change-id:") || lower.starts_with("cc:"));
    if (trailer || lower.starts_with("(cherry picked from")) continue;
    out += std::string(line) + "\n";
  }
  while (base::contains(out, "\n\n\n")) out = base::replace_all(out, "\n\n\n", "\n\n");
  return std::string(base::trim(out));
}

// The areas of a project: the first level at which it has at least three of them.
class Areas {
 public:
  explicit Areas(const guarantees::Assembly& a) {
    for (depth_ = 1; depth_ < 4; ++depth_) {
      std::set<std::string> names;
      for (const auto& p : a.parts) names.insert(of(p.block));
      if (names.size() >= 3) break;
    }
  }
  [[nodiscard]] std::string of(const std::string& block) const {
    std::size_t end = 0;
    for (int i = 0; i < depth_; ++i) {
      end = block.find('.', i == 0 ? 0 : end + 1);
      if (end == std::string::npos) return block;
    }
    return block.substr(0, end);
  }
  // Where most of the blocks lie.
  [[nodiscard]] std::string of(const std::vector<std::string>& blocks) const {
    std::map<std::string, int> count;
    for (const auto& b : blocks) ++count[of(b)];
    const auto best = std::ranges::max_element(count, {}, [](const auto& x) { return x.second; });
    return best == count.end() ? std::string() : best->first;
  }

 private:
  int depth_ = 1;
};

std::string cell(std::string s) { return base::replace_all(base::truncate_utf8(std::move(s), 160), "|", "\\|"); }

}  // namespace

Result<TrialChoice> choose_tasks(const TrialPlan& plan, const guarantees::Assembly& base, analysis::ICodeAnalyzer& analyzer) {
  if (plan.base.starts_with('-') || plan.last.starts_with('-')) return fail("trial", "base and last are commits, not options");
  const auto range = plan.base + ".." + plan.last;
  auto commits = guarantees::commits_of(plan.repository, kMostCommits, range);
  if (!commits) return std::unexpected(commits.error());
  const auto said = messages_of(plan, range);
  if (!said) return std::unexpected(said.error());
  std::ranges::reverse(*commits);
  const Areas areas(base);
  const auto of_area = std::max(1, static_cast<int>(plan.area_share * plan.tasks_most));
  std::map<std::string, int> taken;
  TrialChoice out;
  for (auto& c : *commits) {
    if (static_cast<int>(out.tasks.size()) >= plan.tasks_most) break;
    const auto it = said->find(c.id);
    if (it == said->end()) continue;
    auto skip = [&](std::string why) { out.skipped.push_back({c.id, c.title, std::move(why)}); };
    TrialTask t;
    t.commit = c.id;
    t.title = c.title;
    t.text = text_of(it->second.text);
    const bool had_code = !c.files.empty();
    std::ranges::copy_if(it->second.files, std::back_inserter(t.tests), is_test);
    std::erase_if(c.files, [](const auto& f) { return is_test(f.after.empty() ? f.before : f.after); });
    if (c.files.empty()) {
      skip(had_code ? "only tests" : "no code");
      continue;
    }
    const auto touched = guarantees::touched_by(base, c, analyzer);
    if (touched.blocks.empty()) {
      skip(touched.outside.empty() ? "no function changed: comments, layout, a file that moved" : "outside of the blocks");
      continue;
    }
    const auto lead = leading(t.title);
    if (lead == "revert") {
      skip("takes another commit back");
      continue;
    }
    if (kNoTask.contains(lead)) {
      skip("by its description nothing the program does changes (" + lead + ")");
      continue;
    }
    if (words_in(t.text).size() < kFewWords) {
      skip("its description says too little");
      continue;
    }
    t.area = areas.of(touched.blocks);
    if (taken[t.area] >= of_area) {
      skip(fmt::format("{} has its share of the tasks", t.area));
      continue;
    }
    ++taken[t.area];
    t.kind = kind_of(t.title);
    t.truth = touched.blocks;
    t.outside = touched.outside;
    const auto words = words_in(t.text);
    const std::set<std::string> spoken(words.begin(), words.end());
    for (const auto u : touched.units) {
      const std::string name(base.graph->units[u].plain());
      t.functions.push_back(name);
      const auto last = words_in(name);
      if (!last.empty() && last.back().size() > kShortName && spoken.contains(last.back())) t.tells.push_back(name);
    }
    for (const auto& f : c.files) {
      const auto name = fs::path(f.after.empty() ? f.before : f.after).filename().string();
      if (base::contains(t.text, name)) t.tells.push_back(name);
    }
    t.id = fmt::format("t{:02}", out.tasks.size() + 1);
    out.tasks.push_back(std::move(t));
  }
  return out;
}

std::string to_markdown(const TrialPlan& plan, const TrialChoice& c) {
  std::string out = fmt::format(
      "# Tasks of {}\n\nCommits of {} that are no merges, after {} up to {}, in their order: a commit is a task when it changes code of a block and its description says what "
      "for. At most {} tasks, at most {:.0f} % of them in one area. What each had to change is read from the commit.\n\n",
      plan.name, plan.repository, plan.base, plan.last, plan.tasks_most, plan.area_share * 100);
  out += fmt::format("{} tasks, {} commits left out on the way.", c.tasks.size(), c.skipped.size());
  if (static_cast<int>(c.tasks.size()) < plan.tasks_least) out += fmt::format(" Fewer than the {} that were announced: the history has no more.", plan.tasks_least);
  out += "\n\n| task | commit | kind | area | blocks | tests | names it gives away |\n|---|---|---|---|---|---|---|\n";
  for (const auto& t : c.tasks) {
    out += fmt::format("| {} | {} {} | {} | {} | {} | {} | {} |\n", t.id, t.commit.substr(0, 9), cell(t.title), t.kind, t.area, cell(base::join(t.truth, ", ")), t.tests.size(),
                       cell(base::join(t.tells, ", ")));
  }
  if (c.skipped.empty()) return out;
  std::map<std::string, int> why;
  for (const auto& s : c.skipped) ++why[s.why];
  out += "\n## Left out\n\n";
  for (const auto& [reason, n] : why) out += fmt::format("- {}: {}\n", reason, n);
  out += "\n| commit | why |\n|---|---|\n";
  for (const auto& s : c.skipped) out += fmt::format("| {} {} | {} |\n", s.commit.substr(0, 9), cell(s.title), cell(s.why));
  return out;
}

}  // namespace kk::agents
