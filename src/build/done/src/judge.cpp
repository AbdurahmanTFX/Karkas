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

// The end of what a test wrote, where the verdict stands, in one line of at most so many bytes.
std::string ending(const std::string& text, std::size_t most) {
  auto line = last_lines(text, 8);
  if (line.size() <= most) return line;
  auto from = line.size() - most;
  while (from < line.size() && (static_cast<unsigned char>(line[from]) & 0xC0U) == 0x80U) ++from;  // not in the middle of a letter
  return "..." + line.substr(from);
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
  for (const auto& [id, why] : f.tests.not_tested) {
    if (among(f.changed, id)) out.missing.push_back({"untested", id, "changed, and none of its tests ran: " + why});
    else out.notes.push_back(fmt::format("none of the tests ran of {}: {}", id, why));
  }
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

// Pieces cut out of old code (docs/adr/0124): what others know of them holds, or a person says that it may be another one.
void borders(const Found& f, Done& out) {
  const auto hold = [&](const char* kind, const std::string& block, std::string what, const std::string& output) {
    if (!output.empty()) what += ". It wrote: " + ending(output, 180);  // the shortest told() has no room for it, what to do stands before it
    out.missing.push_back({kind, block, std::move(what)});
  };
  for (const auto& b : f.borders) {
    const auto tests = fmt::format("tests/border/{}/", b.block);
    switch (b.is) {
      case AtBorder::Same: break;
      case AtBorder::NotCovered: out.notes.push_back(fmt::format("the border of {} is not covered: {}", b.block, b.output)); break;
      case AtBorder::NoTest:
        hold("border", b.block, fmt::format("its code changed and nothing holds what others rely on. Write tests of what it did before your change in {}, and "
                                            "say on its card how they run: border \"<command>\", or border none \"<why>\" where no test can reach", tests), "");
        break;
      case AtBorder::BadTest:
        if (b.accepted) {
          out.notes.push_back(fmt::format("{} behaves in another way than before, a person accepted it, and {} say the new one now", b.block, tests));
        } else {
          hold("border", b.block, "its test fails on the code before this task and passes on yours: it has to say what the code did. "
                                  "Is a file missing there that git leaves out, let the command make it", b.output);
        }
        break;
      case AtBorder::NoRun:
        hold("border", b.block, "its test fails on the code before this task and on yours, so it is wrong or something it needs is missing: run it by hand", b.output);
        break;
      case AtBorder::Blind:
        hold("border", b.block, fmt::format("its test passes on the code before this task even when the files of {} are broken there: it tests nothing of them, or an installed package leads it to "
                                            "the present code. Let it load them from the folder it runs in", b.block), "");
        break;
      case AtBorder::Changed:
        if (b.accepted) {
          out.notes.push_back(fmt::format("{} behaves in another way than before, a person accepted it. Its tests still say the old one, change them to the new one: {}", b.block, tests));
        } else {
          hold("behaviour", b.block, fmt::format("its test passed on the code before this task and fails on yours. Repair it, or ask the user with kk_done(ask) when it has to be so: "
                                                 "karkas accept {}", b.block), b.output);
        }
        break;
    }
  }
  if (!f.mute_borders.empty()) out.notes.push_back("no answer from the tests of a border, and none before this task: " + several(f.mute_borders));
  if (!f.in_box.empty()) out.notes.push_back("changed inside the uncut code: " + several(f.in_box, 5));
}

// What keeps the program from running comes first.
void in_order(std::vector<Missing>& missing) {
  static constexpr std::array<std::string_view, 11> kOrder = {"build", "start", "empty-window", "errors", "tests", "behaviour", "border", "stub", "no-body", "unwritten", "untested"};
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
    borders(f, out);
    looked(f, out);
  }
  in_order(out.missing);
  return out;
}

}  // namespace kk::build
