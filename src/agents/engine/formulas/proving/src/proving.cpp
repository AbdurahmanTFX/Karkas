// Tests for guarantees that have none, by a tester who reads the guarantee and not the code.
#include "kk/agents/proving.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "kk/agents/asking.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/tester.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/testing.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

namespace {

struct Open {
  std::string ref, name, claim;  // "lib.ring:put.G1", "put.G1", "stores(items)"
};

// The name with nothing of a longer one around it: "put.G1" is not in "put.G12" nor in "output.G1".
bool named_in(std::string_view text, std::string_view name) {
  auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '.'; };
  for (auto at = text.find(name); at != std::string_view::npos; at = text.find(name, at + 1)) {
    const auto end = at + name.size();
    if ((at == 0 || !word(text[at - 1])) && (end == text.size() || !(std::isalnum(static_cast<unsigned char>(text[end])) != 0))) return true;
  }
  return false;
}

std::string task_text(const guarantees::Assembly& a, const std::string& block, const std::vector<Open>& open) {
  std::string out = "Write tests for the guarantees of " + block + " below, one for each. The name of a test begins with the identifier of its guarantee: \"" + open.front().name +
                    " ...\". The tests there are stay as they are.\n";
  std::vector<const project::Claim*> claims;
  const auto [first, last] = a.of(block);
  for (auto p = first; p < last; ++p) {
    for (const auto* g : a.parts[p].gives) {
      const auto ref = fmt::format("{}.G{}", a.parts[p].id(), g->id);
      if (std::ranges::find(open, ref, &Open::ref) == open.end()) continue;
      claims.push_back(&g->claim);
      std::vector<std::string> heads;
      for (const auto u : guarantees::evidence_of(a, p, *g).units) heads.push_back(guarantees::signature_of(a, u));
      out += fmt::format("{}.G{} {}  by {}\n", a.parts[p].name, g->id, g->claim.str(), base::join(heads, "; "));
    }
  }
  out += "What the words mean:\n" + guarantees::words_of(a.schema->words, claims, true);
  out += "What a test expects comes from the guarantee, the interface and the documents, never from what the code does now. A test that says what the guarantee says and fails "
         "stays as it is: report done and name it in cause.\n";
  return out;
}

// Is there a test for it in the files under `dir`?
bool has_test(const fs::path& dir, const std::string& name) {
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    if (it->is_regular_file(ec) && named_in(base::read_file(it->path()).value_or(""), name)) return true;
  }
  return false;
}

// The line of a run that says that the test of a guarantee failed, "" when none does.
std::string failure_of(const build::TestRun& run, const std::string& block, const std::string& name) {
  for (const auto& b : run.blocks) {
    if (!b.block.empty() && b.block != block) continue;
    for (const auto& f : b.failures) {
      if (named_in(f, name)) return f;
    }
  }
  if (run.ok) return {};
  for (const auto& line : base::split(run.text, '\n')) {
    if (named_in(line, name)) return line;
  }
  return {};
}

}  // namespace

Result<std::string> prove(Desk& desk, const std::string& block) {
  std::vector<Open> open;
  std::string what;
  fs::path tests;
  bool imported = false;
  {
    const auto marks = open_marks(desk, edit::Marks::Disk::Hold);
    if (!marks) return std::unexpected(marks.error());
    const auto& a = (*marks)->assembly();
    const auto* b = a.schema->find(block);
    if (b == nullptr || !b->has_code()) return fail("not_found", fmt::format("there is no block '{}' with code", block));
    int all = 0;
    const auto [first, last] = a.of(block);
    for (auto p = first; p < last; ++p) {
      for (const auto* g : a.parts[p].gives) {
        if (g->inner) continue;
        ++all;
        const auto name = fmt::format("{}.G{}", a.parts[p].name, g->id);
        if (std::ranges::none_of(b->proofs, [&](const project::Proof& x) { return x.part == a.parts[p].name && x.id == g->id; })) open.push_back({block + ":" + name, name, g->claim.str()});
      }
    }
    if (all == 0) return fail("spec.none", fmt::format("{} says no guarantee yet: karkas spec mark {}", block, block));
    if (open.empty()) return fmt::format("each of the {} guarantees of {} has a test\n", all, block);
    if (b->external() && desk.cfg.test_dir.empty()) return fail("evidence", fmt::format("{} is imported code: name the folder of the project's tests in [test] dir of karkas.toml", block));
    imported = b->external();
    tests = imported ? desk.root / desk.cfg.test_dir : a.schema->block_dir(block) / a.schema->project.dirs.tests;
    what = task_text(a, block, open);
  }
  std::vector<std::string> names;
  for (const auto& o : open) names.push_back(o.name);
  desk.say("tests for the guarantees of " + block);
  const auto done = run_guarantee_tester(desk, block, what);
  if (done.status == "cancelled") return fail("cancelled", "stopped by the user");
  auto out = fmt::format("guarantees of {} without a test: {}\nthe tester: {}{}{}\n", block, base::join(names, ", "), done.status,
                         done.fix.empty() ? (done.cause.empty() ? std::string() : ", " + done.cause) : ", " + done.fix, done.cost > 0 ? fmt::format(" (${:.4f})", done.cost) : std::string());
  // The tests of an imported block lie in the folder of the project's tests, where no block has them.
  const auto run = imported ? desk.tests->all_tests({block}) : desk.tests->build_and_test({block});
  desk.reindex();
  if (!run) return std::unexpected(run.error());
  if (!run->cut.empty()) return out + "whether the new tests pass is not known:\n" + run->text;
  if (!run->build_ok) return out + "the tests do not build:\n" + run->build_summary + "\n";
  const auto schema = desk.schema();
  if (!schema) return std::unexpected(schema.error());
  const auto bugs = project::open_bugs(desk.tickets, *schema);
  std::vector<std::string> none;
  for (const auto& o : open) {
    if (!has_test(tests, o.name)) {
      none.push_back(o.name);
      continue;
    }
    const auto failure = failure_of(*run, block, o.name);
    if (failure.empty()) continue;
    std::string ticket;
    if (bugs && bugs->contains(block)) {
      for (const auto& t : bugs->at(block)) {
        if (named_in(t.symptom.value, o.ref)) ticket = t.id;
      }
    }
    if (ticket.empty()) {
      const auto t = desk.tickets.create(project::TicketKind::Bug, "tester", fmt::format("a test of the guarantee {} {} fails on the code as it is: the code or the guarantee is wrong", o.ref, o.claim),
                                         {"block " + block, "evidence " + failure});
      if (!t) return std::unexpected(t.error());
      ticket = t->id;
    }
    out += fmt::format("{} fails on the code as it is -> {}, for you to decide: the code or the guarantee is wrong\n  {}\n", o.name, ticket, failure);
  }
  if (!none.empty()) out += "still without a test: " + base::join(none, ", ") + "\n";
  if (none.size() < open.size()) out += "karkas spec tests links the new tests to their guarantees, karkas spec mutants says whether they notice wrong changes\n";
  return out;
}

}  // namespace kk::agents
