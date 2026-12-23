#pragma once
// What the steps over the formulas share (docs/adr/0095): models that answer one question with one tool, counted together
// against the budget of the step; what it would cost before one is asked; the writer of the cards.
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>

#include "kk/agents/answer_tools.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/edit/marks.hpp"
#include "kk/models/tokens.hpp"

namespace kk::agents {

inline constexpr int kAnswerRepeats = 2;  // a wrong answer may be given again so many times

struct Question {
  std::string role;                // as in [roles]
  std::string system, text;
  std::string block = "root";      // the run is written down under it, a model pinned for it answers
  std::string fallback = "cheap";  // the tier when [roles] names none
  int attempt = 1;
};

class Asker {
 public:
  explicit Asker(Desk& desk, std::string ticket = {}, double budget_usd = -1);  // -1: [spec] budget_usd
  // One run; it may be called from several threads.
  AgentResult ask(const Question& q, AnswerToolHost& host);
  // Why nothing more is asked: the budget or the user. "" when it may be.
  [[nodiscard]] std::string spent() const;
  [[nodiscard]] bool stopped() const;  // by the user
  [[nodiscard]] models::Tokens tokens() const;
  [[nodiscard]] double cost() const;
  [[nodiscard]] std::string bill() const;  // "12K tokens in, 1K out, $0.0123"

 private:
  Desk& desk_;
  std::string ticket_;
  double budget_usd_;
  mutable std::mutex mu_;
  bool stopped_ = false;
  models::Tokens tokens_;
  double cost_ = 0;
};
std::string tier_of(Desk& desk, const Question& q);

// Why a run left no answer that was taken.
std::string no_answer(const AgentResult& run, const AnswerToolHost& host);

// `one` for each of `count` things, so many at a time as agents may run side by side; they start in their order.
void side_by_side(const Desk& desk, std::size_t count, const std::function<void(std::size_t)>& one);

// The price of requests by [prices] of their models; nothing is asked. What an MCP client answers has no price here.
class Estimate {
 public:
  explicit Estimate(Desk& desk) : desk_(desk) {}
  // One answer of `out` tokens; the tokens it reads: the description of the tool it answers with is sent like the rest.
  std::int64_t add(const Question& q, const Tool& answer, std::int64_t out);
  [[nodiscard]] std::string str() const;  // "~12K tokens in, ~1K out, cheap = deepseek-chat, about $0.0123"

 private:
  Desk& desk_;
  models::Tokens all_;
  std::set<std::string> models_;
  double cost_ = 0;
  bool priced_ = true;
};

// The writer of the formulas over the cards and the code as they are now. Functions that only got another name since are
// carried to the cards first.
Result<std::unique_ptr<edit::Marks>> open_marks(Desk& desk, edit::Marks::Disk disk);

}  // namespace kk::agents
