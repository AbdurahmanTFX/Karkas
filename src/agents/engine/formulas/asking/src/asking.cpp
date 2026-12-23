#include "kk/agents/asking.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <semaphore>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/answer_tools.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/models/metrics.hpp"
#include "kk/models/tokens.hpp"

namespace kk::agents {

Asker::Asker(Desk& desk, std::string ticket, double budget_usd)
    : desk_(desk), ticket_(std::move(ticket)), budget_usd_(budget_usd >= 0 ? budget_usd : desk.cfg.spec.budget_usd) {}

std::string tier_of(Desk& desk, const Question& q) {
  return q.block == "root" ? desk.tier_for(q.role, q.fallback) : desk.tier_for(q.role, q.fallback, q.block);
}

AgentResult Asker::ask(const Question& q, AnswerToolHost& host) {
  AgentSpec spec;
  spec.role = Role::Answerer;
  spec.role_name = q.role;
  spec.block = q.block;
  spec.ticket = ticket_;
  spec.tier = tier_of(desk_, q);
  spec.attempt = q.attempt;
  spec.system_text = q.system;
  spec.task_text = q.text;
  spec.max_steps = kAnswerRepeats + 2;
  spec.max_tokens = desk_.cfg.max_tokens_per_run;
  spec.timeout = std::chrono::seconds(desk_.cfg.run_timeout_s);
  auto res = desk_.run(spec, host);
  const std::lock_guard lk(mu_);
  tokens_ += res.tokens;
  cost_ += res.cost;
  stopped_ = stopped_ || res.outcome == "cancelled";
  return res;
}

std::string Asker::spent() const {
  const std::lock_guard lk(mu_);
  if (stopped_ || base::cancel_requested()) return "stopped by the user";
  if (budget_usd_ > 0 && cost_ >= budget_usd_) return fmt::format("the budget of ${:.2f} is used up", budget_usd_);
  const auto most = desk_.cfg.spec.budget_tokens;
  const auto used = tokens_.input + tokens_.output + tokens_.cache_write() + tokens_.cache_read / 10;
  if (most > 0 && used >= most) return fmt::format("the budget of {} tokens is used up", most);
  return {};
}

bool Asker::stopped() const {
  const std::lock_guard lk(mu_);
  return stopped_;
}
models::Tokens Asker::tokens() const {
  const std::lock_guard lk(mu_);
  return tokens_;
}
double Asker::cost() const {
  const std::lock_guard lk(mu_);
  return cost_;
}
std::string Asker::bill() const {
  const std::lock_guard lk(mu_);
  auto out = fmt::format("{} tokens in, {} out", models::short_count(tokens_.input + tokens_.cache_write() + tokens_.cache_read), models::short_count(tokens_.output));
  if (cost_ > 0 && !desk_.cfg.mcp()) out += fmt::format(", ${:.4f}", cost_);  // a client was asked and not the model whose price that is
  return out;
}

std::string no_answer(const AgentResult& run, const AnswerToolHost& host) {
  if (!run.error.empty()) return run.error;
  return host.problem().empty() ? "the model gave no answer (" + run.outcome + ")" : host.problem();
}

void side_by_side(const Desk& desk, std::size_t count, const std::function<void(std::size_t)>& one) {
  std::counting_semaphore<64> room(std::clamp(desk.cfg.max_parallel_agents, 1, 64));
  std::vector<std::future<void>> jobs;
  for (std::size_t i = 0; i < count; ++i) {
    room.acquire();
    jobs.push_back(std::async(std::launch::async, [&, i] {
      struct Leave {
        std::counting_semaphore<64>& room;
        ~Leave() { room.release(); }
      } const leave{room};
      one(i);
    }));
  }
  for (auto& j : jobs) j.get();
}

// A client answers with a model of its own and at its own price: in mode mcp every question, else that of a tier which names it.
std::int64_t Estimate::add(const Question& q, const Tool& answer, std::int64_t out) {
  std::int64_t in = 0;
  for (const auto* text : {&q.system, &q.text, &answer.name, &answer.description, &answer.schema_json}) in += static_cast<std::int64_t>(base::estimate_tokens(*text));
  const models::Tokens t{.input = in, .output = out};
  const auto tier = tier_of(desk_, q);
  const auto model = desk_.cfg.role_tier(tier);
  const bool client = desk_.cfg.mcp() || (model && model->is_mcp());
  models_.insert(tier + (desk_.cfg.mcp() ? " = an MCP client (mode mcp)" : model ? " = " + model->model : ""));
  const auto usd = model && !client ? models::cost_usd(desk_.cfg, model->provider, model->model, t).value_or(0.0) : 0.0;
  cost_ += usd;
  priced_ = priced_ && usd > 0;
  all_ += t;
  return in;
}

std::string Estimate::str() const {
  return fmt::format("~{} tokens in, ~{} out, {}{}", models::short_count(all_.input), models::short_count(all_.output), base::join(std::vector<std::string>(models_.begin(), models_.end()), ", "),
                     priced_ ? fmt::format(", about ${:.4f}", cost_) : std::string(", no price is known for it"));
}

Result<std::unique_ptr<edit::Marks>> open_marks(Desk& desk, edit::Marks::Disk disk) {
  const std::lock_guard lk(desk.mu);
  desk.reindex();
  const auto book = guarantees::Book::open(*desk.idx, desk.analyzer);
  if (!book) return std::unexpected(book.error());
  auto marks = std::make_unique<edit::Marks>((*book)->schema(), (*book)->graph(), disk);
  if (auto r = marks->carry_renames(); !r) return std::unexpected(r.error());
  return marks;
}

}  // namespace kk::agents
