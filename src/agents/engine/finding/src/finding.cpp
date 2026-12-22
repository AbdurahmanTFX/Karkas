#include "kk/agents/finding.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "answers.hpp"
#include "kk/agents/answer_tools.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/finding_options.hpp"
#include "kk/agents/marking.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/guarantees/fog.hpp"
#include "kk/guarantees/search.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

using guarantees::Book;
using json = nlohmann::json;

namespace {

constexpr int kRepeats = 2;             // a wrong answer may be given again so many times
constexpr std::size_t kSuspects = 5;    // parts whose code a model reads, a tie at the end whole
constexpr std::size_t kHint = 5;        // parts a worker hears of

Result<std::unique_ptr<Book>> open_book(Desk& desk) {
  std::lock_guard lk(desk.mu);
  desk.reindex();
  return Book::open(*desk.idx, desk.analyzer);
}

class Finding {
 public:
  Finding(Desk& desk, const FindingOptions& o) : desk_(desk), o_(o) {}

  Result<Found> run() {
    if (auto r = open(); !r) return std::unexpected(r.error());
    if (auto r = o_.formula.empty() ? translate() : take_formula(); !r) return std::unexpected(r.error());
    search();
    std::string fog;
    if (weak()) {
      auto r = into_the_fog();
      if (!r) return std::unexpected(r.error());
      fog = std::move(*r);
    }
    const bool localize = o_.localize.value_or(desk_.cfg.spec.localize) && task_.kind == "repair" && !result_.rows.empty();
    if (localize) locate();
    if (task_.kind == "repair") ask_the_tests();
    found_.formula = guarantees::task_line(task_);
    found_.text = to_text(result_, book_->subjects(), {.top = o_.top}) + fog + tests_text() + causes_text();
    if (!task_.proposed.empty()) found_.text += "the dictionary has no word for: " + base::join(task_.proposed, ", ") + "\n";
    for_workers();
    return std::move(found_);
  }

 private:
  VoidResult open() {
    auto b = open_book(desk_);
    if (!b) return std::unexpected(b.error());
    book_ = std::move(*b);
    if (book_->schema().words.own().words.empty()) return fail("spec.words", "the project has no dictionary (words.ksl): nothing can be said in its words yet. karkas spec mark writes the first formulas");
    return {};
  }

  VoidResult take_formula() {
    auto t = guarantees::parse_task(o_.formula);
    if (!t) return std::unexpected(t.error());
    if (const auto wrong = guarantees::check_task(book_->schema().words, *t); !wrong.empty()) return fail("spec.task", base::join(wrong, "\n"));
    task_ = std::move(*t);
    return {};
  }

  // One run of a model that answers with the tool of `host`.
  AgentResult ask(const char* role, const char* fallback, const std::string& system, std::string text, AnswerToolHost& host) {
    AgentSpec spec;
    spec.role = Role::Answerer;
    spec.role_name = role;
    spec.block = "root";
    spec.ticket = o_.ticket;
    spec.tier = desk_.tier_for(role, fallback);
    spec.system_text = system;
    spec.task_text = std::move(text);
    spec.max_steps = kRepeats + 2;
    spec.max_tokens = desk_.cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(desk_.cfg.run_timeout_s);
    auto res = desk_.run(spec, host);
    found_.tokens += res.tokens;
    found_.cost += res.cost;
    return res;
  }

  VoidResult translate() {
    if (base::trim(o_.text).empty()) return fail("spec.task", "an empty request");
    const auto& words = book_->schema().words;
    AnswerToolHost host(request_tool(), [&](const json& j) -> std::string {
      auto t = task_of(j);
      if (!t) return "- " + t.error().message;
      if (const auto wrong = guarantees::check_task(words, *t); !wrong.empty()) return "- " + base::join(wrong, "\n- ");
      task_ = std::move(*t);
      return {};
    }, kRepeats);
    const auto res = ask("translator", "cheap", desk_.prompt("translator", {{"predicates", guarantees::predicates_text(words)}}),
                         fmt::format("--- the words of the project\n{}--- the request{}\n{}\n", all_words(words), o_.bug ? " (a bug)" : "", base::trim(o_.text)), host);
    if (host.taken()) return {};
    if (res.outcome == "cancelled") return fail("cancelled", "stopped by the user");
    return fail("spec.task", "the request could not be said in the words of the project: " +
                                 (!res.error.empty() ? res.error : !host.problem().empty() ? host.problem() : "no answer (" + res.outcome + ")"));
  }

  void search() { result_ = guarantees::search(book_->schema().words, book_->subjects(), task_); }
  [[nodiscard]] bool weak() const { return result_.rows.empty() || result_.rows.front().score < desk_.cfg.spec.min_score || !result_.uncovered.empty(); }

  // Nobody who has a formula answers well: the parts without one, by the words of the request and of its claims.
  Result<std::string> into_the_fog() {
    std::string about = o_.text;
    for (const auto& c : task_.need) about += " " + c.str();
    std::vector<std::size_t> near;
    std::vector<std::string> names;
    for (const auto& r : result_.rows) {
      const auto& id = book_->subjects()[r.subject].id;
      if (const auto at = book_->assembly().find(id)) near.push_back(*at);
      names.push_back(id);
    }
    const auto most = static_cast<std::size_t>(std::max(0, desk_.cfg.spec.fog));
    const auto fog = most == 0 ? std::vector<guarantees::Guess>{} : guarantees::guess(book_->assembly(), about, near, most);
    if (fog.empty()) return std::string();
    if (!o_.mark) {
      std::vector<std::string> ids;
      for (const auto& g : fog) ids.push_back(book_->assembly().parts[g.part].id());
      return "no formula yet, their code speaks of it: " + base::join(ids, ", ") + "\n";
    }
    auto marked = mark(desk_, {.about = about, .found = names, .parts = static_cast<int>(most), .ticket = o_.ticket});
    if (!marked) return std::unexpected(marked.error());
    found_.tokens += marked->tokens;
    found_.cost += marked->cost;
    if (marked->parts.empty()) return std::string();
    if (auto r = open(); !r) return std::unexpected(r.error());
    search();
    return "got a formula on the way: " + base::join(marked->parts, ", ") + "\n";
  }

  // A model reads the code of the parts the search put first and names the lines.
  void locate() {
    const auto& a = book_->assembly();
    std::string text = fmt::format("--- the report\n{}\n--- the search put these parts first, for {}\n", base::trim(o_.text), guarantees::task_line(task_));
    std::vector<std::size_t> shown;
    std::vector<std::string> left;
    int room = desk_.cfg.spec.slice_tokens;
    for (std::size_t i = 0; i < result_.rows.size(); ++i) {
      if (i >= kSuspects && result_.rows[i].first != result_.rows[kSuspects - 1].first) break;
      const auto part = a.find(book_->subjects()[result_.rows[i].subject].id);
      if (!part) continue;
      const auto code = static_cast<int>(base::estimate_tokens(guarantees::code_of(a, a.parts[*part].units)));
      if (code > room) {
        left.push_back(a.parts[*part].id());
        continue;
      }
      const auto s = guarantees::slice_of(a, *part, {.budget = room, .far = false});
      room -= s.tokens;
      text += s.text;
      shown.push_back(*part);
    }
    if (!left.empty()) text += "--- not shown, they are too long: " + base::join(left, ", ") + "\n";
    if (shown.empty()) return;
    AnswerToolHost host(cause_tool(), [&](const json& j) { return causes_of(a, shown, j, causes_, more_); }, kRepeats);
    (void)ask("localizer", "medium", desk_.prompt("localizer", {}), text, host);
    if (!host.taken()) {
      causes_.clear();
      more_.clear();
    }
  }

  // The parts the failing tests run, by the last `karkas spec tests`. A help beside the search: no map, no line.
  void ask_the_tests() {
    const auto map = build::load_tests(build::tests_file(desk_.root));
    if (!map) return;
    suspects_ = build::suspects(*map, book_->assembly());
    if (suspects_.size() > kSuspects) suspects_.resize(kSuspects);
  }

  [[nodiscard]] std::string tests_text() const {
    std::vector<std::string> of;
    for (const auto& s : suspects_) of.push_back(fmt::format("{} {:.2f} ({} failing, {} passing)", s.part, s.score, s.failed, s.passed));
    return of.empty() ? std::string() : "the failing tests run these parts, 1.00 = all of them and no passing one: " + base::join(of, ", ") + "\n";
  }

  [[nodiscard]] std::string causes_text() const {
    std::string out;
    for (const auto& c : causes_) out += fmt::format("  {} {}\n", c.part, c.str());
    if (!out.empty()) out = "a model read their code, the cause is most likely here:\n" + out;
    if (!more_.empty()) out += "it would look into: " + base::join(more_, ", ") + "\n";
    return out;
  }

  // What the worker of each block hears.
  void for_workers() {
    std::map<std::string, std::vector<std::string>> lines;
    for (const auto& r : result_.rows) {
      const auto& s = book_->subjects()[r.subject];
      if (lines[s.block].size() >= kHint) continue;
      std::vector<std::string> gives;
      for (const auto& h : r.hits) gives.push_back(h.via.claim.str());
      std::string line = fmt::format("- {} {}", s.id, base::join(gives, "; "));
      std::set<std::string> functions;
      const auto part = book_->assembly().find(s.id);
      for (const auto* g : part ? book_->assembly().parts[*part].gives : std::vector<const project::Give*>{}) {
        if (std::ranges::any_of(r.hits, [&](const auto& h) { return h.via.id == fmt::format("G{}", g->id); })) functions.insert(g->evidence.begin(), g->evidence.end());
      }
      if (!functions.empty()) line += "  in " + base::join(std::vector<std::string>(functions.begin(), functions.end()), ", ");
      for (const auto& c : causes_) {
        if (c.part == s.id) line += "; most likely " + c.str();
      }
      lines[s.block].push_back(std::move(line));
    }
    for (const auto& [block, of] : lines) {
      found_.of_block[block] = "The search by guarantees puts these parts of your block first (read them first, the cause may still be elsewhere):\n" + base::join(of, "\n") + "\n";
    }
  }

  Desk& desk_;
  FindingOptions o_;
  std::unique_ptr<Book> book_;
  guarantees::Task task_;
  guarantees::SearchResult result_;
  std::vector<Cause> causes_;
  std::vector<std::string> more_;
  std::vector<build::Suspect> suspects_;
  Found found_;
};

}  // namespace

Result<Found> find(Desk& desk, const FindingOptions& o) { return Finding(desk, o).run(); }

bool finds_first(Desk& desk) {
  if (!desk.cfg.spec.find) return false;
  const auto schema = desk.schema();
  if (!schema || schema->words.own().words.empty()) return false;
  const auto book = open_book(desk);
  if (!book) return false;
  const auto& parts = (*book)->assembly().parts;
  return (*book)->marked() > 0 && (*book)->marked() >= desk.cfg.spec.find_from * static_cast<double>(parts.size());
}

}  // namespace kk::agents
