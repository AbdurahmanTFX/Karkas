#pragma once
// Agent roles, tools and the contract between the agent loop and the program (9).
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/models/tokens.hpp"
#include "kk/models/types.hpp"

namespace kk::agents {

namespace fs = std::filesystem;

// An Answerer has no work of its own: it gets everything in its request and gives one answer (docs/adr/0095). The Assistant talks
// with the human in the chat and hands work to the others (docs/adr/0098).
enum class Role { Architect, Orchestrator, Navigator, Worker, Tester, Designer, Answerer, Assistant };
std::string_view to_string(Role r);

struct Tool {
  std::string name;
  std::string description;
  std::string schema_json;  // JSON Schema of the input (Claude API: input_schema)
  std::string narrow_json = {};  // the same, with what this one question allows: for a server that holds the answer to it (ADR 0097)
};

struct ToolCall {
  std::string id, name, input_json;
};

struct ToolOutcome {
  std::string content;  // text returned to the model (compact KSL where possible)
  bool is_error = false;
  bool terminal = false;  // report / dispatch / close / propose_change / answer end the run (9.4)
  std::vector<models::Image> images;  // pictures that go with the text (the designer's screenshots, docs/adr/0093)
  std::chrono::milliseconds held{0};  // how long others worked for it, agents or a build: no time of this run (docs/adr/0098)
};

class IToolHost {
 public:
  virtual ~IToolHost() = default;
  [[nodiscard]] virtual std::vector<Tool> tools() const = 0;
  virtual ToolOutcome call(const ToolCall& c) = 0;
  // The words of an answer that also has calls, before these are made: a conversation shows them at once (docs/adr/0098).
  virtual void said(const std::string& /*text*/) {}
  // Paths read through the tools (journal check: the tester never reads impl/).
  [[nodiscard]] virtual std::vector<std::string> reads() const { return {}; }
};

// Words of a conversation, the human's or the assistant's.
struct Said {
  bool human = true;
  std::string text;
  bool operator==(const Said&) const = default;
};

struct AgentSpec {
  Role role = Role::Worker;
  std::string role_name;  // journal name, e.g. "worker", "tester", "navigator", "ask"
  std::string block;      // "" / "root" for the orchestrator
  std::string ticket;
  std::string tier;       // strong | medium | cheap | local
  int attempt = 1;
  std::string system_text;   // instructions + KSL reference (stable, cached)
  std::string context_text;  // stable block context (views, api/) — cached
  std::vector<Said> history;  // a conversation: what was said before the task, the oldest first (docs/adr/0098)
  std::string task_text;     // ticket path view + task (changes per run)
  bool converses = false;    // an answer in plain words, without a tool call, is the end of the run and not a mistake
  int max_steps = 25;
  long long max_tokens = 0;  // token budget of the run; 0 = none
  std::chrono::seconds timeout{1800};
};

struct AgentResult {
  std::string outcome;        // terminal | answer | max_steps | budget | timeout | end_turn | refusal | error | cancelled
  std::string terminal_tool;  // name of the terminal tool that ended the run
  std::string terminal_input; // its JSON input
  std::string final_text;
  std::string error;
  std::string model, provider;
  models::Tokens tokens;
  double cost = 0;
  int steps = 0;
  std::int64_t ms = 0;
  std::vector<std::string> reads;
  std::string journal;
  [[nodiscard]] bool terminal() const { return outcome == "terminal"; }
};

// Builds the model client for a tier; replaced in tests by scripted providers.
using ProviderFactory = std::function<Result<std::unique_ptr<models::IProvider>>(const std::string& tier)>;

}  // namespace kk::agents
