#include "kk/agents/marking.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/answer_tools.hpp"
#include "kk/agents/asking.hpp"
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
#include "kk/project/schema.hpp"
#include "order.hpp"
#include "request.hpp"

namespace kk::agents {

using edit::Marks;
using json = nlohmann::json;

namespace {

constexpr std::int64_t kAnswer = 700;  // tokens of a formula, for the estimate

class Marking {
 public:
  Marking(Desk& desk, const MarkingOptions& o) : desk_(desk), o_(o), asker_(desk, o.ticket, o.budget_usd) {}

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
  [[nodiscard]] Tool tool_for(const std::string& id, bool partly) const { return formula_tool(marks_->assembly(), *marks_->assembly().find(id), partly); }
  // What was left out as dead, and how to get it all the same.
  [[nodiscard]] std::string cold() const {
    if (cold_.empty()) return {};
    constexpr std::size_t kShown = 20;
    const std::vector<std::string> ids(cold_.begin(), cold_.begin() + static_cast<std::ptrdiff_t>(std::min(kShown, cold_.size())));
    return fmt::format("cold, left out (no code uses it, no test names it, nobody changed it for a year), name one to mark it: {}{}\n", base::join(ids, ", "),
                       cold_.size() > kShown ? fmt::format(" and {} more", cold_.size() - kShown) : "");
  }
  [[nodiscard]] std::string said_forgotten() const { return forgotten_.empty() ? "" : fmt::format("{} formulas that were there are dropped first\n", forgotten_.size()); }
  [[nodiscard]] static Question question(const std::string& id, const char* role) { return {.role = role, .block = id.substr(0, id.rfind(':'))}; }

  Result<Marked> run() {
    for (const auto& wave : waves_) side_by_side(desk_, wave.size(), [&](std::size_t i) { one(wave[i]); });
    desk_.reindex();
    if (asker_.stopped() && done_.empty()) return fail("cancelled", "marking stopped by the user");
    Marked out{text(), {}, asker_.tokens(), asker_.cost()};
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
      const auto dead = dead_of(a);
      cold_.clear();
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
        if (dead.contains(g.part)) {
          cold_.push_back(p.id());
          continue;
        }
        parts.insert(g.part);
        if (!p.declared) undivided.insert(p.block);
      }
      if (undivided.empty()) return parts;
      for (const auto& b : undivided) {
        if (auto r = marks_->divide(b); !r) return std::unexpected(r.error());
      }
    }
  }

  // Dead code is worth no formula until somebody names its block or part.
  [[nodiscard]] std::set<std::size_t> dead_of(const guarantees::Assembly& a) const {
    const auto* b = marks_->schema().find(o_.what.substr(0, o_.what.rfind(':')));
    if (o_.behind || (b != nullptr && b->has_code())) return {};
    const auto dead = guarantees::cold(a);
    return {dead.begin(), dead.end()};
  }

  // The parts to ask about, those a part uses before it; parts that wait for each other together.
  VoidResult choose() {
    const auto colon = o_.what.rfind(':');
    const auto scope = o_.what.substr(0, colon);
    const auto& schema = marks_->schema();
    if (!scope.empty() && schema.find(scope) == nullptr) return fail("not_found", fmt::format("there is no block '{}'", scope));
    if (o_.afresh && (o_.behind || !o_.about.empty())) return fail("args", "afresh drops the formulas that are there, and these parts are chosen by them: name a block instead");
    if (!o_.about.empty()) {
      auto parts = nearest([&](const std::string& b) { return scope.empty() || b == scope || project::Schema::is_under(scope, b); });
      if (!parts) return std::unexpected(parts.error());
      in_waves(std::move(*parts));
      return {};
    }
    if (o_.afresh) {
      if (auto r = forget(scope); !r) return r;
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
      const auto dead = dead_of(a);
      for (std::size_t i = 0; i < a.parts.size(); ++i) {
        const auto& p = a.parts[i];
        if (!(scope.empty() || p.block == scope || project::Schema::is_under(scope, p.block))) continue;
        if (!has_formula(p) && dead.contains(i) && !forgotten_.contains(p.id())) cold_.push_back(p.id());
        else if (o_.behind ? old.contains(i) : o_.again || old.contains(i) || !has_formula(p)) chosen.insert(i);
      }
    }
    in_waves(std::move(chosen));
    return {};
  }

  VoidResult forget(const std::string& scope) {
    const auto& a = marks_->assembly();
    std::optional<std::size_t> one;
    if (o_.what != scope) {
      const auto at = guarantees::part_named(a, o_.what);
      if (!at) return std::unexpected(at.error());
      one = *at;
    }
    for (std::size_t i = 0; i < a.parts.size(); ++i) {
      const auto& p = a.parts[i];
      if (has_formula(p) && (one ? i == *one : scope.empty() || p.block == scope || project::Schema::is_under(scope, p.block))) forgotten_.insert(p.id());
    }
    for (const auto& id : forgotten_) {
      if (auto r = marks_->forget(id); !r) return r;
    }
    return {};
  }

  void in_waves(std::set<std::size_t> chosen) {
    const auto& a = marks_->assembly();
    for (const auto& wave : waves_of(a, std::move(chosen))) {
      auto& ids = waves_.emplace_back();
      for (const auto i : wave) ids.push_back(a.parts[i].id());
    }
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
    Tool tool;
    {
      std::lock_guard lk(mu_);
      auto why = asker_.spent();
      if (why.empty() && o_.parts > 0 && started_ >= o_.parts) why = fmt::format("{} part(s) were asked for", o_.parts);
      if (!why.empty()) {
        left_.push_back(id);
        why_left_ = std::move(why);
        return;
      }
      ++started_;
      req = request(id);
      system_text = system("marker");
      tool = tool_for(id, req.partly);
    }
    if (req.code_tokens > desk_.cfg.spec.slice_tokens) {
      finish({id, fmt::format("its code alone is {} tokens, [spec] slice_tokens is {}: divide it further or raise the limit", req.code_tokens, desk_.cfg.spec.slice_tokens), false});
      return;
    }
    desk_.say("formula of " + id);
    edit::MarkResult result;
    auto q = question(id, "marker");
    q.system = system_text;
    q.text = req.text;
    bool partly = req.partly;
    for (int round = 0;; ++round) {
      AnswerToolHost host(tool, [&](const json& j) { return write(id, j, partly, result); }, kAnswerRepeats);
      q.attempt = round + 1;
      const auto res = asker_.ask(q, host);
      if (!host.taken()) {
        if (round > 0) break;  // the formula of the round before stands
        finish({id, no_answer(res, host), false});
        return;
      }
      if (round >= desk_.cfg.spec.critic_rounds) break;
      const auto remarks = criticise(id, round);
      if (remarks.empty()) break;
      std::lock_guard lk(mu_);
      partly = true;
      tool = tool_for(id, true);
      q.text = fmt::format("{}\n--- a reviewer of this formula says\n{}Take what is right: answer with \"whole\": false and only what changes. When nothing is right answer {{\"whole\": false}}.\n",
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
    std::string out;
    auto q = question(id, "critic");
    q.attempt = round + 1;
    std::set<std::string> known{"new"};
    {
      std::lock_guard lk(mu_);
      const auto& a = marks_->assembly();
      const auto part = *a.find(id);
      for (const auto& line : base::split(claims_of(a.parts[part]), '\n')) known.insert(line.substr(0, line.find(' ')));
      const auto text = request_for(a, part, nullptr, desk_.cfg.spec.slice_tokens).text;
      q.text = "Check the formula of the part " + id + ".\n" + text.substr(text.find('\n') + 1);
      q.system = system("critic");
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
    }, kAnswerRepeats);
    (void)asker_.ask(q, host);
    return host.taken() ? out : std::string();
  }

  void finish(Done d) {
    std::lock_guard lk(mu_);
    done_.push_back(std::move(d));
  }

  [[nodiscard]] std::string text() const {
    if (waves_.empty()) return "nothing to do: every part has a formula for the code it has now\n" + cold();
    const auto dropped = said_forgotten();
    const auto written = std::ranges::count_if(done_, &Done::written);
    std::string out = written == static_cast<std::ptrdiff_t>(done_.size()) ? fmt::format("the formulas of {} parts", written) : fmt::format("the formulas of {} of {} parts", written, done_.size());
    out += ": " + asker_.bill() + "\n";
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
    return dropped + out + cold();
  }

  Desk& desk_;
  MarkingOptions o_;
  Asker asker_;
  std::unique_ptr<Marks> marks_;
  std::vector<std::vector<std::string>> waves_;
  std::vector<std::string> cold_;
  std::set<std::string> forgotten_;  // parts that had a formula before
  std::mutex mu_;  // the writer and what is counted
  int started_ = 0;
  std::vector<Done> done_;
  std::vector<std::string> left_;
  std::string why_left_;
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
  const auto system = m.system("marker");
  const auto tool = formula_tool();
  std::string lines;
  Estimate all(desk);
  int parts = 0;
  for (const auto& wave : m.waves()) {
    for (const auto& id : wave) {
      if (base::cancel_requested()) return fail("cancelled", "stopped by the user");
      auto q = Marking::question(id, "marker");
      q.system = system;
      q.text = m.request(id).text;
      const auto in = all.add(q, tool, kAnswer);
      ++parts;
      lines += fmt::format("  {:<44} ~{} tokens\n", id, in);
    }
  }
  if (parts == 0) return "nothing to do: every part has a formula for the code it has now\n" + m.cold();
  const int rounds = desk.cfg.spec.critic_rounds;
  return m.said_forgotten() + fmt::format("the formulas of {} parts, one answer each: {}\n", parts, all.str()) +
         (rounds > 0 ? fmt::format("with {} round(s) of a critic up to {} times that\n", rounds, 1 + 2 * rounds) : "") + lines + m.cold();
}

}  // namespace kk::agents
