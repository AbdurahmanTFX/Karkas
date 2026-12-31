#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string_view>

#include "kk/base/text.hpp"
#include "kk/build/done.hpp"
#include "kk/project/compare.hpp"
#include "several.hpp"

namespace kk::build {

namespace {

bool among(const std::vector<std::string>& list, const std::string& what) { return std::ranges::contains(list, what); }

std::string place(const project::Issue& i) { return i.loc.file.empty() ? std::string() : fmt::format(" ({}:{})", i.loc.file, i.loc.line); }

std::string first_lines(const std::string& text, std::size_t most) {
  auto lines = base::split(text, '\n');
  if (lines.size() > most) lines.resize(most);
  return base::join(lines, " | ");
}

std::string last_lines(const std::string& text, std::size_t most) {
  auto lines = base::split(text, '\n');
  if (lines.size() > most) lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(most));
  return base::join(lines, " | ");
}

// The kind an issue holds the work with; "" = it only warns.
std::string kind_of(const project::Issue& i) {
  if (i.severity == 'E') return "errors";
  if (i.code == "D10") return "stub";
  return i.code == "D13" ? "no-body" : "";
}

void issues(const Found& f, Done& out) {
  const auto delta = project::compare_issues(f.before, f.now);
  for (const auto& i : delta.added) {
    const auto kind = kind_of(i);
    if (kind.empty()) continue;
    const auto* todo = kind == "stub" ? ". Write the call where it belongs, or take the link off the card when it is not needed"
                       : kind == "no-body" ? ". Write it, or take the declaration out" : "";
    out.missing.push_back({kind, i.block, i.code + " " + i.message + place(i) + todo});
  }
  std::map<std::string, int> old;
  for (const auto& i : delta.kept) {
    if (const auto kind = kind_of(i); !kind.empty()) ++old[i.code];
  }
  std::vector<std::string> parts;
  for (const auto& [code, n] : old) parts.push_back(fmt::format("{} {}", n, code));
  if (!parts.empty()) out.notes.push_back("there before this task, not held against it: " + base::join(parts, ", ") + " (karkas check lists them)");
}

// Whether the build passed: without one nothing else can be asked.
bool build(const Found& f, Done& out) {
  if (!f.tests.cut.empty()) {
    out.missing.push_back({"build", "", "the build or the tests did not come to their end: " + f.tests.cut});
    return false;
  }
  if (f.tests.build_ok) return true;
  const auto said = f.tests.errors.empty() ? first_lines(f.tests.build_summary, 6) : first_lines(base::join(f.tests.errors, "\n"), 6);
  out.missing.push_back({"build", f.tests.broken.size() == 1 ? f.tests.broken.front() : "", "the project does not build: " + said});
  return false;
}

void tests(const Found& f, Done& out) {
  bool named = false;
  std::vector<std::string> known;
  for (const auto& b : f.tests.blocks) {
    const auto fails = [](const Counts& c) { return c.pass < c.total; };
    if (!b.build_failed && b.failures.empty() && !fails(b.contract) && !fails(b.unit) && !fails(b.integration)) continue;
    named = true;
    const auto is_known = std::ranges::any_of(f.known, [&](const std::string& k) { return k == b.block || project::Schema::is_under(b.block, k); });
    if (is_known) known.push_back(b.block);
    else out.missing.push_back({"tests", b.block, "its tests fail: " + first_lines(base::join(b.failures, "\n"), 5)});
  }
  if (!known.empty()) out.notes.push_back("fail, and have an open bug ticket: " + several(known));
  if (!named && !f.tests.ok) out.missing.push_back({"tests", "", "tests fail: " + last_lines(f.tests.text, 8)});

  const auto told = [&](const std::vector<Found::Test>& list, const std::string& what, const std::string& todo) {
    std::map<std::string, std::vector<std::string>> mine, others;
    for (const auto& t : list) (among(f.changed, t.block) ? mine : others)[t.block].push_back(t.file);
    for (const auto& [block, files] : mine) out.missing.push_back({"untested", block, several(files, 3) + " " + what + ". " + todo});
    std::vector<std::string> names;
    for (const auto& [block, files] : others) names.insert(names.end(), files.begin(), files.end());
    if (!names.empty()) out.notes.push_back(several(names, 3) + " " + what);
  };
  told(f.left_out, "is compiled by no target, so nobody runs it", "Put it into the build and into ctest");
  told(f.idle_tests, "checks nothing", "Ask what the block has to do, and compare the answer");
  std::vector<std::string> bare;
  for (const auto& id : f.no_tests) {
    if (among(f.changed, id)) out.missing.push_back({"untested", id, "changed, and it has no test. Write one of what its card promises"});
    else bare.push_back(id);
  }
  if (!bare.empty()) out.notes.push_back("without a test: " + several(bare));
}

void looked(const Found& f, Done& out) {
  const auto& l = f.look;
  const auto said = l.output.empty() ? std::string() : ". It wrote: " + last_lines(l.output, 5);
  if (l.crashed) {
    out.missing.push_back({"start", "", fmt::format("the program crashes when it starts (exit code {}){}", l.exit_code, said)});
    return;
  }
  if (l.window == Seen::Empty) {
    out.missing.push_back({"empty-window", "", "the program starts, but its window is one empty colour: nothing is drawn. Look what the first screen has to show" + said});
    return;
  }
  if (!l.started) {
    if (!l.why.empty()) out.notes.push_back("the program was not started: " + l.why);
  } else if (l.ended && l.exit_code != 0) {
    out.notes.push_back(fmt::format("the program ended by itself with code {}{}{}", l.exit_code, l.why.empty() ? "" : ": " + l.why, said));
  } else if (!l.window && !l.ended && !l.why.empty()) {
    out.notes.push_back("the program starts; its window was not looked at: " + l.why);
  } else if (l.window == Seen::Nothing && !l.ended) {
    out.notes.push_back("the program starts and opens no window");
  }
}

// What keeps the program from running comes first.
void in_order(std::vector<Missing>& missing) {
  static constexpr std::array<std::string_view, 9> kOrder = {"build", "start", "empty-window", "errors", "tests", "stub", "no-body", "unwritten", "untested"};
  std::ranges::stable_sort(missing, {}, [](const Missing& m) { return std::ranges::find(kOrder, m.kind) - kOrder.begin(); });
}

}  // namespace

Done judge(const Found& f) {
  Done out;
  out.checked = true;
  issues(f, out);
  if (!f.unwritten.empty()) {
    if (f.building) {
      for (const auto& id : f.unwritten) out.missing.push_back({"unwritten", id, "it is on the schema and has no code yet"});
    } else {
      out.notes.push_back("designed, not written yet: " + several(f.unwritten));
    }
  }
  if (build(f, out)) {
    tests(f, out);
    looked(f, out);
  }
  in_order(out.missing);
  return out;
}

}  // namespace kk::build
