#include "kk/agents/marking.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <semaphore>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/answer_tools.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/marking_options.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/fog.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/models/metrics.hpp"
#include "kk/models/tokens.hpp"
#include "kk/project/schema.hpp"
#include "open_marks.hpp"
#include "request.hpp"

namespace kk::agents {

using edit::Marks;
using json = nlohmann::json;

namespace {

constexpr int kRepeats = 2;            // a wrong answer may be given again so many times
constexpr std::int64_t kAnswer = 700;  // tokens of a formula, for the estimate

bool has_formula(const guarantees::PartNode& p) { return !p.gives.empty() || !p.needs.empty(); }

class Marking {
 public:
  Marking(Desk& desk, const MarkingOptions& o) : desk_(desk), o_(o) {}

  VoidResult open(Marks::Disk disk) {
    auto m = open_marks(desk_, disk);
    if (!m) return std::unexpected(m.error());
    marks_ = std::move(*m);
    return choose();
  }

  [[nodiscard]] const std::vector<std::vector<std::string>>& waves() const { return waves_; }
  [[nodiscard]] std::string system(const char* prompt) {
    return desk_.prompt(prompt, {{"predicates", guarantees::predicates_text(marks_->schema().words)}});
  }
  [[nodiscard]] Request request(const std::string& id) const {
    const auto& a = marks_->assembly();
    const auto part = *a.find(id);
    const auto behind = guarantees::behind(a);
    const auto old = std::ranges::find(behind, part, &guarantees::Behind::part);
    return request_for(a, part, old == behind.end() || o_.again ? nullptr : &*old, desk_.cfg.spec.slice_tokens);
  }
  [[nodiscard]] std::string tier_of(const std::string& id) { return desk_.tier_for("marker", "cheap", id.substr(0, id.rfind(':'))); }

  Result<Marked> run() {
    for (const auto& wave : waves_) {
      std::counting_semaphore<64> room(std::clamp(desk_.cfg.max_parallel_agents, 1, 64));
      std::vector<std::future<void>> jobs;
      for (const auto& id : wave) {
        room.acquire();  // the parts start in their order
        jobs.push_back(std::async(std::launch::async, [&, id] {
          one(id);
          room.release();
        }));
      }
      for (auto& j : jobs) j.get();
    }
    desk_.reindex();
    if (stopped_ && done_.empty()) return fail("cancelled", "marking stopped by the user");
    Marked out{text(), {}, tokens_, cost_};
    for (const auto& d : done_) {
      if (d.written) out.parts.push_back(d.part);
    }
    std::ranges::sort(out.parts);
    return out;
  }

 private:
  struct Done {
    std::string part, text;
    bool written = false;
  };

  // The parts without a formula whose code speaks of the text; a block among them that is not divided yet is, then its parts.
  Result<std::set<std::size_t>> nearest(const std::function<bool(const std::string& block)>& inside) {
    const auto most = static_cast<std::size_t>(o_.parts > 0 ? o_.parts : std::max(0, desk_.cfg.spec.fog));
    for (;;) {
      const auto& a = marks_->assembly();
      std::vector<std::size_t> found;
      for (const auto& id : o_.found) {
        if (const auto at = a.find(id)) found.push_back(*at);
      }
      std::set<std::size_t> parts;
      std::set<std::string> undivided;
      for (const auto& g : guarantees::guess(a, o_.about, found, a.parts.size())) {
        const auto& p = a.parts[g.part];
        if (parts.size() == most) break;
        if (!inside(p.block)) continue;
        parts.insert(g.part);
        if (!p.declared) undivided.insert(p.block);
      }
      if (undivided.empty()) return parts;
      for (const auto& b : undivided) {
        if (auto r = marks_->divide(b); !r) return std::unexpected(r.error());
      }
    }
  }

  // The parts to ask about, those a part uses before it; parts that wait for each other together.
  VoidResult choose() {
    const auto colon = o_.what.rfind(':');
    const auto scope = o_.what.substr(0, colon);
    const auto& schema = marks_->schema();
    if (!scope.empty() && schema.find(scope) == nullptr) return fail("not_found", fmt::format("there is no block '{}'", scope));
    if (!o_.about.empty()) {
      auto parts = nearest([&](const std::string& b) { return scope.empty() || b == scope || project::Schema::is_under(scope, b); });
      if (!parts) return std::unexpected(parts.error());
      in_waves(std::move(*parts));
      return {};
    }
    std::vector<std::string> undivided;
    for (const auto& p : marks_->assembly().parts) {
      if (!p.declared && (scope.empty() || project::Schema::is_under(scope, p.block) || p.block == scope)) undivided.push_back(p.block);
    }
    for (const auto& b : undivided) {
      if (o_.behind) break;  // what is not divided has no formula that could be behind
      if (auto r = marks_->divide(b); !r) return std::unexpected(r.error());
    }
    const auto& a = marks_->assembly();
    std::set<std::size_t> chosen;
    if (colon != std::string::npos) {
      const auto at = guarantees::part_named(a, o_.what);
      if (!at) return std::unexpected(at.error());
      chosen.insert(*at);
    } else {
      std::set<std::size_t> old;
      for (const auto& b : guarantees::behind(a)) old.insert(b.part);
      for (std::size_t i = 0; i < a.parts.size(); ++i) {
        const auto& p = a.parts[i];
        if (!(scope.empty() || p.block == scope || project::Schema::is_under(scope, p.block))) continue;
        if (o_.behind ? old.contains(i) : o_.again || old.contains(i) || !has_formula(p)) chosen.insert(i);
      }
    }
    in_waves(std::move(chosen));
    return {};
  }

  void in_waves(std::set<std::size_t> chosen) {
    const auto& a = marks_->assembly();
    while (!chosen.empty()) {
      std::vector<std::size_t> free;
      std::size_t least = a.parts.size() + 1, best = *chosen.begin();
      for (const auto i : chosen) {
        const auto waits = static_cast<std::size_t>(std::ranges::count_if(a.parts[i].uses, [&](std::size_t k) { return chosen.contains(k); }));
        if (waits == 0) free.push_back(i);
        if (waits < least) std::tie(least, best) = std::pair(waits, i);
      }
      if (free.empty()) free.push_back(best);  // a circle: who waits for the fewest goes first
      std::vector<std::string> ids;
      for (const auto i : free) {
        ids.push_back(a.parts[i].id());
        chosen.erase(i);
      }
      waves_.push_back(std::move(ids));
    }
  }

  // Why no part may start any more, "" when it may.
  [[nodiscard]] std::string spent() const {
    const auto& spec = desk_.cfg.spec;
    const double usd = o_.budget_usd >= 0 ? o_.budget_usd : spec.budget_usd;
    if (stopped_ || base::cancel_requested()) return "stopped by the user";
    if (o_.parts > 0 && started_ >= o_.parts) return fmt::format("{} part(s) were asked for", o_.parts);
    if (usd > 0 && cost_ >= usd) return fmt::format("the budget of ${:.2f} is used up", usd);
    const auto used = tokens_.input + tokens_.output + tokens_.cache_write() + tokens_.cache_read / 10;
    if (spec.budget_tokens > 0 && used >= spec.budget_tokens) return fmt::format("the budget of {} tokens is used up", spec.budget_tokens);
    return {};
  }

  // One run of a model that answers with `tool`.
  AgentResult ask(const std::string& id, const char* role, const std::string& tier, const std::string& system, const std::string& text, int round, AnswerToolHost& host) {
    AgentSpec spec;
    spec.role = Role::Answerer;
    spec.role_name = role;
    spec.block = id.substr(0, id.rfind(':'));
    spec.ticket = o_.ticket;
    spec.tier = tier;
    spec.attempt = round + 1;
    spec.system_text = system;
    spec.task_text = text;
    spec.max_steps = kRepeats + 2;
    spec.max_tokens = desk_.cfg.max_tokens_per_run;
    spec.timeout = std::chrono::seconds(desk_.cfg.run_timeout_s);
    auto res = desk_.run(spec, host);
    std::lock_guard lk(mu_);
    tokens_ += res.tokens;
    cost_ += res.cost;
    stopped_ = stopped_ || res.outcome == "cancelled";
    return res;
  }

  // What is wrong with an answer; a right one is written.
  std::string write(const std::string& id, const json& j, bool partly, edit::MarkResult& into) {
    auto d = edit::draft_from_json(j);
    if (!d) return "- " + d.error().message;
    if (partly && !j.contains("whole")) d->whole = false;
    if (d->whole && d->gives.empty() && d->needs.empty()) return "- the formula says nothing: name what a caller can rely on, or what the part relies on";
    std::lock_guard lk(mu_);
    auto r = marks_->write_formula(id, *d);
    if (!r) return "- " + r.error().message;
    if (!r->problems.empty()) return "- " + base::join(r->problems, "\n- ");
    into.added.insert(into.added.end(), r->added.begin(), r->added.end());
    into.changed.insert(into.changed.end(), r->changed.begin(), r->changed.end());
    into.gone.insert(into.gone.end(), r->gone.begin(), r->gone.end());
    into.words.insert(into.words.end(), r->words.begin(), r->words.end());
    return {};
  }

  void one(const std::string& id) {
    Request req;
    std::string system_text;
    {
      std::lock_guard lk(mu_);
      if (auto why = spent(); !why.empty()) {
        left_.push_back(id);
        why_left_ = std::move(why);
        return;
      }
      ++started_;
      req = request(id);
      system_text = system("marker");
    }
    if (req.code_tokens > desk_.cfg.spec.slice_tokens) {
      finish({id, fmt::format("its code alone is {} tokens, [spec] slice_tokens is {}: divide it further or raise the limit", req.code_tokens, desk_.cfg.spec.slice_tokens), false});
      return;
    }
    desk_.say("formula of " + id);
    edit::MarkResult result;
    auto text = req.text;
    bool partly = req.partly;
    for (int round = 0;; ++round) {
      AnswerToolHost host(formula_tool(), [&](const json& j) { return write(id, j, partly, result); }, kRepeats);
      const auto res = ask(id, "marker", tier_of(id), system_text, text, round, host);
      if (!host.taken()) {
        if (round > 0) break;  // the formula of the round before stands
        finish({id, !res.error.empty() ? res.error : !host.problem().empty() ? host.problem() : "the model gave no answer (" + res.outcome + ")", false});
        return;
      }
      if (round >= desk_.cfg.spec.critic_rounds) break;
      const auto remarks = criticise(id, round);
      if (remarks.empty()) break;
      std::lock_guard lk(mu_);
      partly = true;
      text = fmt::format("{}\n--- a reviewer of this formula says\n{}Take what is right: answer with \"whole\": false and only what changes. When nothing is right answer {{\"whole\": false}}.\n",
                         request(id).text, remarks);
    }
    std::vector<std::string> marks;
    auto say = [&](char sign, const std::vector<std::string>& ids) {
      for (const auto& x : std::set<std::string>(ids.begin(), ids.end())) marks.push_back(sign + x);
    };
    say('+', result.added);
    say('~', result.changed);
    say('-', result.gone);
    if (marks.empty()) marks.emplace_back("holds");
    finish({id, base::join(marks, " ") + (result.words.empty() ? "" : "  new words: " + base::join(result.words, ", ")), true});
  }

  // What a second model says of the formula that was just written, a line each; "" when it is good.
  std::string criticise(const std::string& id, int round) {
    std::string text, system_text, out;
    std::set<std::string> known{"new"};
    {
      std::lock_guard lk(mu_);
      const auto& a = marks_->assembly();
      const auto part = *a.find(id);
      for (const auto& line : base::split(claims_of(a.parts[part]), '\n')) known.insert(line.substr(0, line.find(' ')));
      text = request_for(a, part, nullptr, desk_.cfg.spec.slice_tokens).text;
      text = "Check the formula of the part " + id + ".\n" + text.substr(text.find('\n') + 1);
      system_text = system("critic");
    }
    AnswerToolHost host(remarks_tool(), [&](const json& j) -> std::string {
      out.clear();
      if (!j.contains("remarks") || !j["remarks"].is_array()) return "- remarks must be a list";
      std::string wrong;
      for (const auto& r : j["remarks"]) {
        const auto claim = base::json_text(r, "claim"), issue = base::json_text(r, "issue"), what = base::json_text(r, "suggestion");
        if (!known.contains(claim)) wrong += fmt::format("- '{}' is no line of the formula\n", claim);
        if (!known_issue(issue)) wrong += fmt::format("- '{}' is no issue: too_weak, too_strong, wrong_role, wrong_condition, missing or wrong_need\n", issue);
        if (what.empty()) wrong += "- a remark needs a suggestion\n";
        out += fmt::format("- {} {}: {}\n", claim, issue, what);
      }
      return std::string(base::trim(wrong));
    }, kRepeats);
    (void)ask(id, "critic", desk_.tier_for("critic", "cheap", id.substr(0, id.rfind(':'))), system_text, text, round, host);
    return host.taken() ? out : std::string();
  }

  void finish(Done d) {
    std::lock_guard lk(mu_);
    done_.push_back(std::move(d));
  }

  [[nodiscard]] std::string text() const {
    if (waves_.empty()) return "nothing to do: every part has a formula for the code it has now\n";
    const auto written = std::ranges::count_if(done_, &Done::written);
    std::string out = written == static_cast<std::ptrdiff_t>(done_.size()) ? fmt::format("the formulas of {} parts", written) : fmt::format("the formulas of {} of {} parts", written, done_.size());
    out += fmt::format(": {} tokens in, {} out", models::short_count(tokens_.input + tokens_.cache_write() + tokens_.cache_read), models::short_count(tokens_.output));
    out += cost_ > 0 ? fmt::format(", ${:.4f}\n", cost_) : "\n";
    auto done = done_;
    std::ranges::stable_sort(done, {}, &Done::part);
    for (const auto& d : done) out += d.written ? fmt::format("  {}  {}\n", d.part, d.text) : fmt::format("  {}  not written: {}\n", d.part, d.text);
    const auto& a = marks_->assembly();
    std::vector<std::string> open;
    for (const auto& s : a.support) {
      if (s.met == guarantees::Met::Nobody || s.met == guarantees::Met::Broken) open.push_back(fmt::format("  {}.A{} {}", a.parts[s.part].id(), s.need->id, s.need->claim.str()));
    }
    if (!open.empty()) out += "nobody guarantees what these rely on:\n" + base::join(open, "\n") + "\n";
    if (!left_.empty()) {
      auto left = left_;
      std::ranges::sort(left);
      out += fmt::format("left ({}): {}\n", why_left_, base::join(left, ", "));
    }
    return out;
  }

  Desk& desk_;
  MarkingOptions o_;
  std::unique_ptr<Marks> marks_;
  std::vector<std::vector<std::string>> waves_;
  std::mutex mu_;  // the writer and what is counted
  int started_ = 0;
  bool stopped_ = false;
  std::vector<Done> done_;
  std::vector<std::string> left_;
  std::string why_left_;
  models::Tokens tokens_;
  double cost_ = 0;
};

}  // namespace

Result<Marked> mark(Desk& desk, const MarkingOptions& o) {
  Marking m(desk, o);
  if (auto r = m.open(Marks::Disk::Write); !r) return std::unexpected(r.error());
  return m.run();
}

Result<std::string> mark_estimate(Desk& desk, const MarkingOptions& o) {
  Marking m(desk, o);
  if (auto r = m.open(Marks::Disk::Hold); !r) return std::unexpected(r.error());
  const auto system = static_cast<std::int64_t>(base::estimate_tokens(m.system("marker")));
  std::string lines, models_used;
  models::Tokens all;
  double cost = 0;
  bool priced = true;
  int parts = 0;
  std::set<std::string> models_named;
  for (const auto& wave : m.waves()) {
    for (const auto& id : wave) {
      const models::Tokens t{.input = system + static_cast<std::int64_t>(base::estimate_tokens(m.request(id).text)), .output = kAnswer};
      const auto name = m.tier_of(id);
      const auto tier = desk.cfg.role_tier(name);
      models_named.insert(name + (tier ? " = " + tier->model : ""));
      const auto usd = tier ? models::cost_usd(desk.cfg, tier->provider, tier->model, t) : Result<double>(fail("price", "no tier"));
      if (usd) cost += *usd;
      else priced = false;
      all += t;
      ++parts;
      lines += fmt::format("  {:<44} ~{} tokens\n", id, t.input);
    }
  }
  if (parts == 0) return std::string("nothing to do: every part has a formula for the code it has now\n");
  models_used = base::join(std::vector<std::string>(models_named.begin(), models_named.end()), ", ");
  return fmt::format("the formulas of {} parts, one answer each: ~{} tokens in, ~{} out, {}{}\n", parts, models::short_count(all.input), models::short_count(all.output), models_used,
                     priced ? fmt::format(", about ${:.4f}", cost) : std::string(", no price is known for it")) +
         (desk.cfg.spec.critic_rounds > 0 ? fmt::format("with {} round(s) of a critic up to {} times that\n", desk.cfg.spec.critic_rounds, 1 + 2 * desk.cfg.spec.critic_rounds) : "") + lines;
}

}  // namespace kk::agents
