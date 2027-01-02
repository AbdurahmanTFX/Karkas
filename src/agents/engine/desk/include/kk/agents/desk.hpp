#pragma once
// What every step of the engine works with: the project, its schema and index, the models, the tests, the tickets and
// the changes, and the ways to write on them. The steps themselves are free functions over a Desk& (docs/adr/0094).
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/build/testing.hpp"
#include "kk/edit/changes.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::models {

namespace fs = std::filesystem;
struct DiscoverOptions;
class IHttpTransport;
class RunLauncher;
}  // namespace kk::models

namespace kk::agents {

struct EngineOptions {
  ProviderFactory providers;      // default: make_provider for the tier
  build::ITestService* tests = nullptr;  // default: TestService (gen cmake + cmake + ctest)
  analysis::ICodeAnalyzer* analyzer = nullptr;
  std::function<void(const std::string&)> progress;  // one-line status messages
  // Where the MCP clients that start by themselves are looked for (docs/adr/0076); default: this machine. Tests give a
  // home of their own: a client of the machine never starts in a test.
  std::shared_ptr<const models::DiscoverOptions> discover;
  std::function<void()> library;  // brings what is new in the library of the internet, before the architect is offered its blocks (docs/adr/0118)
};

struct Desk {
  // Opens the project index; fails without throwing (6.6).
  static Result<std::unique_ptr<Desk>> open(fs::path root, project::Config cfg, EngineOptions opts);
  ~Desk();
  Desk(const Desk&) = delete;
  Desk& operator=(const Desk&) = delete;

  fs::path root;
  project::Config cfg;
  EngineOptions opts;
  // Mode mcp with [agents] launch = "claude": the sessions that serve the runs of this engine (ADR 0029).
  std::unique_ptr<models::RunLauncher> launcher;
  std::unique_ptr<models::IHttpTransport> http;
  std::unique_ptr<build::ITestService> own_tests;
  build::ITestService* tests = nullptr;
  std::unique_ptr<analysis::Index> idx;
  std::unique_ptr<analysis::ICodeAnalyzer> own_analyzer;
  analysis::ICodeAnalyzer* analyzer = nullptr;
  std::recursive_mutex mu;
  project::TicketStore tickets;
  edit::ChangeStore changes;
  ProviderFactory providers;
  std::map<std::string, std::string> navigator_tier;  // scope → tier after escalations

  void say(const std::string& m);
  void say_spent(const AgentResult& r);  // which AI a run had and what it took: "deepseek-chat · 3 steps · $0.0021"
  void reindex();
  Result<project::Schema> schema();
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
  std::string blocked_reason(const project::Ticket& t);
  std::string tier_for(const std::string& role, const std::string& fallback);
  // A model pinned for the block ([blocks], [levels]; ADR 0011) beats the role's tier.
  std::string tier_for(const std::string& role, const std::string& fallback, std::string_view block);
  void trail(const std::string& tid, const project::TrailEntry& e, const std::vector<std::string>& facts = {});
  void note(const std::string& tid, const std::string& text);
  void set_status(const std::string& tid, project::TicketStatus s);
  std::string last_tests(const std::string& block);
  // The blocks that come from the shop get their code (docs/adr/0096); what was laid, "" = nothing. `blocks`: those that got some.
  std::string lay_nodes(std::vector<std::string>* blocks = nullptr);

 private:
  // The blocks with code that work with these, without them; sorted.
  std::vector<std::string> beside(const std::vector<std::string>& blocks);
  // What the tests of `ids` say of the new version of these: which pass, which fail since then, and which blocks have none.
  std::string tried_beside(const std::vector<std::string>& renewed, const std::vector<std::string>& ids, const std::optional<build::TestRun>& before);
  Desk(fs::path r, project::Config c, EngineOptions o);
  // The models of the tiers: the API, or the queue of the MCP clients (ADR 0024, 0055).
  [[nodiscard]] Result<std::unique_ptr<models::IProvider>> provider_of(const std::string& tier);
  // The clients whose sessions serve the turns of this project's agents (ADR 0029, 0055).
  void start_clients();
};

}  // namespace kk::agents
