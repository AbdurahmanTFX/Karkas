#include "kk/agents/ask.hpp"

#include <chrono>
#include <cstddef>
#include <fmt/format.h>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

#include "kk/agents/ask_tools.hpp"
#include "kk/agents/changes.hpp"
#include "kk/agents/context.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/schema_tools.hpp"
#include "kk/agents/step_text.hpp"
#include "kk/agents/types.hpp"
#include "kk/agents/whole.hpp"
#include "kk/core/model.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/index/code_files.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

// The code of a block that fits [limits] ask_code_bytes, without its tests; "" when it does not (docs/adr/0088).
std::string small_code(Desk& desk, const core::Schema& s, const core::Block& b) {
  if (desk.cfg.ask_code_bytes <= 0 || !b.has_code()) return {};
  std::string out;
  for (const auto& f : index::collect_code_files(s)) {
    if (f.block != b.id || f.role == "test" || f.role == "mock") continue;
    auto text = core::read_file(desk.root / f.path);
    if (!text) return {};
    out += "=== " + f.path + "\n" + *text + (text->ends_with('\n') ? "" : "\n");
    if (out.size() > static_cast<std::size_t>(desk.cfg.ask_code_bytes)) return {};
  }
  return out;
}

}  // namespace

std::string ask(Desk& desk, const std::string& block, const std::string& question, const std::string& tid) {
  auto s = desk.schema();
  if (!s) return s.error().message;
  const auto* b = s->find(block);
  if (b == nullptr) return "unknown block " + block;
  // Reading a small block costs less than a session of its agent: 27 of the 77 sessions of the first site were asks.
  if (auto code = small_code(desk, *s, *b); !code.empty()) {
    core::TrailEntry e;
    e.type = core::TrailEntry::Type::Answer;
    e.attrs = {{"at", block}};
    e.text = fmt::format("the program showed its code ({} bytes)", code.size());
    desk.trail(tid, e);
    return fmt::format("{} is small, here is its code; find the answer in it and do not ask {} again:\n{}", block, block, code);
  }
  AgentSpec spec;
  spec.role = b->has_code() ? Role::Worker : Role::Navigator;
  spec.role_name = "ask";
  spec.block = block;
  spec.ticket = tid;
  spec.tier = desk.tier_for("ask", "cheap", block);
  spec.system_text = desk.prompt("asked", {{"block", block}});
  spec.context_text = context_for(desk, b->has_code() ? Role::Worker : Role::Navigator, block);
  spec.task_text = "Question: " + question;
  spec.max_steps = 6;  // read a file or two, then answer; 4 ran out before the answer (T-0004)
  spec.max_tokens = desk.cfg.max_tokens_per_run;
  spec.timeout = std::chrono::seconds(300);
  AskToolHost host(*desk.idx, *s, block);
  auto res = desk.runner().run(spec, host);
  std::string answer;
  if (res.terminal_tool == "answer") {
    auto j = json::parse(res.terminal_input, nullptr, false);
    if (j.is_object()) answer = sget(j, "text");
  }
  if (answer.empty()) answer = res.final_text.empty() ? "no answer (" + res.outcome + ")" : res.final_text;
  // At most ~80 tokens (10.5), cut on a code point and a word boundary, never mid-word.
  if (core::estimate_tokens(answer) > 80) {
    std::size_t keep = answer.size();
    while (keep > 20 && core::estimate_tokens(std::string_view(answer).substr(0, keep)) > 78) keep = keep * 9 / 10;
    auto cut = core::truncate_utf8(answer, keep);
    if (auto sp = cut.find_last_of(" \n"); sp != std::string::npos && sp > cut.size() / 2) cut.resize(sp);
    answer = cut + "...";
  }
  core::TrailEntry e;
  e.type = core::TrailEntry::Type::Answer;
  e.attrs = {{"at", block}};
  e.text = shorten(answer, 400);
  desk.trail(tid, e);
  return answer;
}

SchemaCallbacks callbacks(Desk& desk, const std::string& tid, const std::map<std::string, std::string>* answered) {
  SchemaCallbacks cb;
  cb.ask = [&desk, tid](const std::string& b, const std::string& q) { return ask(desk, b, q, tid); };
  cb.run_tests = [&desk](const std::string& b) {
    auto r = desk.tests->build_and_test({b});
    return r ? r->text : r.error().message;
  };
  cb.check_change = [&desk](const std::string& diff) -> std::string {
    auto ok = check_proposal(desk.root, diff);
    return ok ? std::string() : ok.error().message;
  };
  if (answered != nullptr) {
    cb.excluded = [answered](const std::string& b) -> std::string {
      for (const auto& [blk, why] : *answered) {
        if (core::Schema::is_under(blk, b)) return blk == b ? why : blk + " " + why;
      }
      return {};
    };
  }
  return cb;
}

}  // namespace kk::agents
