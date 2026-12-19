#pragma once
// What every step of the engine works with: the project, its schema and index, the models, the tests, the tickets and
// the changes, and the ways to write on them. The steps themselves are free functions over a Desk& (docs/adr/0093).
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/changes.hpp"
#include "kk/agents/testing.hpp"
#include "kk/agents/types.hpp"
#include "kk/core/config.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/tickets.hpp"
#include "kk/index/index.hpp"
#include "kk/llm/clients.hpp"
#include "kk/llm/http.hpp"

namespace kk::llm {
struct DiscoverOptions;
class IHttpTransport;
}  // namespace kk::llm

namespace kk::agents {

class RunLauncher;

struct EngineOptions {
  ProviderFactory providers;      // default: make_provider for the tier
  ITestService* tests = nullptr;  // default: TestService (gen cmake + cmake + ctest)
  index::ICodeAnalyzer* analyzer = nullptr;
  std::function<void(const std::string&)> progress;  // one-line status messages
  // Where the MCP clients that start by themselves are looked for (docs/adr/0076); default: this machine. Tests give a
  // home of their own: a client of the machine never starts in a test.
  std::shared_ptr<const llm::DiscoverOptions> discover;
};

struct Desk {
  // Opens the project index; fails without throwing (6.6).
  static kk::Result<std::unique_ptr<Desk>> open(fs::path root, core::Config cfg, EngineOptions opts);
  ~Desk();
  Desk(const Desk&) = delete;
  Desk& operator=(const Desk&) = delete;

  fs::path root;
  core::Config cfg;
  EngineOptions opts;
  // Mode mcp with [agents] launch = "claude": the sessions that serve the runs of this engine (ADR 0029).
  std::unique_ptr<RunLauncher> launcher;
  std::unique_ptr<llm::IHttpTransport> http;
  std::unique_ptr<ITestService> own_tests;
  ITestService* tests = nullptr;
  std::unique_ptr<index::Index> idx;
  std::unique_ptr<index::ICodeAnalyzer> own_analyzer;
  index::ICodeAnalyzer* analyzer = nullptr;
  std::recursive_mutex mu;
  core::TicketStore tickets;
  ChangeStore changes;
  ProviderFactory providers;
  std::map<std::string, std::string> navigator_tier;  // scope → tier after escalations

  void say(const std::string& m);
  void reindex();
  kk::Result<core::Schema> schema();
  std::string prompt(const std::string& name, std::vector<std::pair<std::string, std::string>> vars);
  // One run of an agent, with the models of this desk.
  AgentResult run(const AgentSpec& spec, IToolHost& host);
  // A fingerprint of everything a human changes to unblock a ticket: every card, every api/,
  // the frozen set and the AI the agents run on (ADR 0081: another AI may well answer otherwise).
  // The same fingerprint means nothing was done since the last run.
  std::string state_hash();
  // The AI of the agents: the mode, which model each role, level and block goes to, and what each model is.
  std::string ai_fingerprint() const;
  // Why running the ticket again would only repeat its last run (empty if it may run): a
  // change of the ticket still waits for approval, or the last run stopped on something only
  // a human resolves and nothing a human changes (cards, api/, approvals) changed since.
  std::string blocked_reason(const core::Ticket& t);
  std::string tier_for(const std::string& role, const std::string& fallback);
  // A model pinned for the block ([blocks], [levels]; ADR 0011) beats the role's tier.
  std::string tier_for(const std::string& role, const std::string& fallback, std::string_view block);
  void trail(const std::string& tid, const core::TrailEntry& e, const std::vector<std::string>& facts = {});
  void note(const std::string& tid, const std::string& text);
  void set_status(const std::string& tid, core::TicketStatus s);
  std::string last_tests(const std::string& block);

 private:
  Desk(fs::path r, core::Config c, EngineOptions o);
  // The models of the tiers: the API, or the queue of the MCP clients (ADR 0024, 0055).
  [[nodiscard]] kk::Result<std::unique_ptr<llm::IProvider>> provider_of(const std::string& tier);
  // The clients whose sessions serve the turns of this project's agents (ADR 0029, 0055).
  void start_clients();
};

}  // namespace kk::agents
