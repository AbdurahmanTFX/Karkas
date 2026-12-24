#include <fmt/format.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/agents/trial_plan.hpp"
#include "kk/agents/trial_report.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"

namespace kk::agents {

namespace fs = std::filesystem;

namespace {

// Below it a person writes what the program does not know.
constexpr const char* kBelow = "\n<!-- below this line: what else is announced; karkas trial announce keeps it -->\n";
// Whoever is asked something in a trial.
const std::vector<std::string> kPrompts = {"critic", "ksl_formula", "localizer", "marker", "translator", "trial_orchestrator", "trial_worker"};

std::string prompt(const std::string& name) { return std::string(base::templates::get("prompts/" + name + ".txt").value_or("")); }

std::string sides_text(const TrialPlan& p) {
  std::string out;
  for (const auto& s : p.sides) {
    const auto model = s.model.empty() ? p.model : s.model;
    if (s.name == "A") out += fmt::format("- **A**: Claude Code with its own tools, model {}.\n", model);
    if (s.name == "B") out += fmt::format("- **B**: A with Karkas as it is: its guide, its subagents, its MCP server; model {}.\n", model);
    if (s.name == "G") out += fmt::format("- **G**: A with another index of the code ({}); model {}.\n", s.mcp, model);
    if (s.name == "K") {
      out += fmt::format("- **K**: an orchestrator (model {}) that sees guarantees, never code: it searches them, reads cards and sends workers (model {}), one block each. A run in which it "
                         "reads code does not count; what its workers read outside of their block is counted.\n",
                         model, s.worker.empty() ? model : s.worker);
    }
    if (s.name == "K1") out += fmt::format("- **K1**: A with the search and one line that tells to begin with it; model {}. It parts the use of the search from the use of the orchestrator.\n", model);
  }
  return out;
}

}  // namespace

std::string announcement(const TrialPlan& p, const std::string& version) {
  const auto& g = p.gate;
  std::string out = fmt::format(
      "# {}: what is measured, and what counts\n\n"
      "Written before the first task was chosen. `prereg.sha256` closes this file, `trial.json` and `prompts/`. A change after that goes to `DEVIATIONS.md` with its reason and is named in the "
      "report.\n\n"
      "Program: Karkas {}. Repository: {}, cards at `{}`, tasks up to `{}`.\n\n",
      p.name, version, p.repository, p.base, p.last);
  out +=
      "## Questions\n\n"
      "| | question | answered by |\n|---|---|---|\n"
      "| H1 | Does the search by guarantees put the block that has to change on a short list? | the search over all tasks, no run |\n"
      "| H2 | Does K take less than A for a task, the marking counted? | tokens and money of whole runs |\n"
      "| H3 | Does K solve no fewer tasks than A? | the hidden checks |\n"
      "| H4 | Is the profile v1.1 better than legacy on tasks nobody tuned it on? | the same cards and formulas, both profiles |\n"
      "| H5 | Does K take less than B and G? | whole runs, no threshold |\n"
      "| H6 | Does the gain come from the search or from handing out tickets? | K1 against A and against K |\n\n"
      "H1 to H3 decide. H4 to H6 and the ablations explore: no correction for many comparisons is made, and none is claimed.\n\n";
  out += "## Sides\n\n" + sides_text(p) +
         fmt::format("\nEvery task, every side, {} times, in an order drawn with the seed {}. Each run has a copy of its own of the code before the task, without the history after it, at most ${:.2f} and "
                     "{} minutes; a side that starts the program of another one does not count, the run is done again. Sign-in: {}.\n\n",
                     p.reps, p.seed, p.run_usd, p.run_minutes, p.auth);
  out += fmt::format(
      "## Tasks\n\n"
      "- The commits after the base that are no merges, in their order; {} to {} tasks. With fewer the report says so and no threshold moves.\n"
      "- One is a task when it changes code of a block, not only tests, and its description says what for. Left out: comments and layout, renames and refactoring, versions, reverts, descriptions of "
      "fewer than four words. Every one that is left out stands in `selection.md` with its reason.\n"
      "- At most {:.0f} % of the tasks in one area.\n"
      "- What had to change is read from the commit by the program: the functions whose code it changed, their parts and blocks.\n"
      "- The text is that of the commit without its trailers. A person may write it anew when it says too little or names files and functions: such texts are marked and counted apart.\n"
      "- The hidden check: the tests the commit changed, or a script a person wrote, run with `{}`. It has to fail before the change and to pass after it three times, otherwise the task counts for "
      "the search only.\n"
      "- The cards are written before the tasks are chosen; the translator sees neither code nor cards.\n\n",
      p.tasks_least, p.tasks_most, p.area_share * 100, p.check);
  out +=
      "## Measures\n\n"
      "Search, for a task with the blocks T that had to change and the blocks R that were found:\n"
      "- found at all: T and R have one in common. Among the first three: the best place of T, a tie counted at its last place, is at most 3. Alone: it stands first without an equal.\n"
      "- recall: the share of T in R. Size: the blocks in R, the median.\n"
      "- after reading: for a bug a model reads the first places and names the cause; its first one lies in T.\n\n"
      "Whole runs, the unit is the task (the runs of a task are one number: the share that was solved, the medians of tokens, money and time):\n"
      "- every token counts: input, output, read from and written to the cache, of every model, also in runs that failed. Money by the prices Claude Code reports.\n"
      "- K against A: the geometric mean of the ratios with a 95 % interval (10,000 samples of the tasks) and Wilcoxon's signed ranks; the difference of the solved shares with a 90 % interval.\n"
      "- with the marking: (all of K + writing the cards and saying the tasks) / all of A. Paid after: that cost / (the mean of A - the mean of K) tasks.\n"
      "- shares of the search with intervals of Wilson; two profiles by McNemar's exact test.\n\n";
  out += fmt::format("## Profiles of the search\n\n{}. The first counts, the others are ablations.\n\n", base::join(p.profiles, ", "));
  out += fmt::format(
      "## What has to come out\n\n| measure | threshold |\n|---|---|\n"
      "| found at all | at least {:.0f} % of the tasks |\n| among the first three | at least {:.0f} % |\n| first, alone | at least {:.0f} % |\n| size of an answer, median | at most {:g} blocks |\n"
      "| recall, tasks that add | at least {:.0f} % |\n| the cause of a bug first after reading | at least {:.0f} % |\n| tokens the orchestrator reads to know where, median | at most {:g} |\n"
      "| solved, K against A | the interval of the difference lies above -{:.0f} points |\n| tokens, K with the marking against A | at most {:g} |\n| paid after | at most {:g} tasks |\n"
      "| time, K against A | at most {:g} |\n\n"
      "A person decides, with the intervals and the misses in view.\n",
      g.hit_any * 100, g.hit_3 * 100, g.alone * 100, g.found, g.recall_add * 100, g.cause * 100, g.seen, g.worse * 100, g.cost, g.pays_after, g.time);
  return out;
}

VoidResult announce(const fs::path& dir, const std::string& version) {
  const auto plan = load_plan(dir);
  if (!plan) return std::unexpected(plan.error());
  const auto file = dir / "PREREG.md";
  const auto old = base::read_file(file).value_or("");
  const auto at = old.find(kBelow);
  if (auto r = base::write_file(file, announcement(*plan, version) + kBelow + (at == std::string::npos ? "" : old.substr(at + std::string_view(kBelow).size()))); !r) return r;
  for (const auto& p : kPrompts) {
    if (auto r = base::write_file(dir / "prompts" / (p + ".txt"), prompt(p)); !r) return r;
  }
  return {};
}

std::vector<std::string> not_as_announced(const fs::path& dir, const std::string& version) {
  const auto plan = load_plan(dir);
  if (!plan) return {plan.error().message};
  std::vector<std::string> out;
  if (!base::read_file(dir / "PREREG.md").value_or("").starts_with(announcement(*plan, version) + kBelow)) out.emplace_back("PREREG.md does not say what trial.json and this program would do");
  for (const auto& p : kPrompts) {
    if (base::read_file(dir / "prompts" / (p + ".txt")).value_or("") != prompt(p)) out.push_back("prompts/" + p + ".txt is not what this program tells its models");
  }
  return out;
}

}  // namespace kk::agents
