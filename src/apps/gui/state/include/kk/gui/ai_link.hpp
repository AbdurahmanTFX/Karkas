#pragma once
// The AI of the project as the window knows it (ADR 0011, 0024, 0055): karkas.toml, what was found on this machine, whether the
// agents can work, and every change of those settings.
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/gui/ai_choices.hpp"
#include "kk/gui/aside.hpp"
#include "kk/gui/worker.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/discover.hpp"
#include "kk/models/health.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/project/config.hpp"

namespace kk::gui {

class State;

class AiLink {
 public:
  explicit AiLink(State& s);

  struct Said {        // what the AI pages say over their rows
    std::string text;  // what was done, or what failed
    std::string next;  // what is left to do by hand
    bool failed = false;
  };
  [[nodiscard]] const project::Config& cfg() const { return cfg_; }
  [[nodiscard]] const std::string& cfg_error() const { return cfg_error_; }
  [[nodiscard]] const models::DiscoveryResult& found() const { return found_; }
  [[nodiscard]] const models::AiHealth& health() const { return health_; }
  [[nodiscard]] bool scanning() const { return scanning_; }
  [[nodiscard]] bool scanned() const { return scanned_; }  // at least once
  [[nodiscard]] const std::string& launch_now() const { return launch_now_; }
  [[nodiscard]] const std::vector<std::string>& launch_clients() const { return launch_clients_; }
  [[nodiscard]] const Said& said() const { return said_; }
  // The AI the agents use, in a few words, or what it lacks (status bar, chat, start of the settings).
  struct Status {
    std::string text;
    bool ready = false;
    std::string detail;
  };
  void open_pages();
  [[nodiscard]] Status status() const;
  [[nodiscard]] std::string chat_ai() const;  // who answers in the chat (ADR 0098): the model, or how a client gets its turns
  void start_scan();
  void poll_scan();
  void connect_api(const models::DiscoveredApi& api);
  void add_api(const models::DiscoveredApi& api);
  void connect_client(const std::string& client_id, bool switch_mode);
  // Opens the chat of an AI of this computer in the project (docs/adr/0130); with a block it is told whose work it is, and runs the model that
  // was chosen for it.
  void open_client(const std::string& client_id, const std::string& block = {});
  void disconnect_client(const std::string& client_id);
  void disconnect_api(const models::DiscoveredApi& api);
  void set_client(const std::string& client);
  void set_launch(bool on);
  void reload();
  static void sync_claude_agents(const std::filesystem::path& root, const project::Config& cfg);
  // What the AI pages say over their rows: what was done (and what is left to do by hand), or what failed.
  void say(std::string text, std::string next = {});
  void report(const VoidResult& r);
  void set_pin(const std::string& section, const std::string& key, const std::string& tier);  // "" = unpin
  // How much a model thinks (docs/adr/0109): `map` "" with a role or "task", "levels" or "blocks"; "" = nothing chosen there.
  void set_effort(const std::string& map, const std::string& key, const std::string& level);
  // The models an AI of the project can run besides its own (docs/adr/0109), none where Karkas knows of none; and how much the one that a
  // place names can be asked to think.
  [[nodiscard]] const std::vector<models::ModelOffer>& offers(const std::string& tier) const;
  [[nodiscard]] std::vector<std::string> efforts(const std::string& tier) const;
  [[nodiscard]] std::string model_name(const std::string& tier) const;  // "Sonnet"; "" = what its client runs by itself
  void set_task_ai(const std::string& tier);                            // who works for now, before every other choice; "" = the choices
  // What a list of models shows (docs/adr/0119), and one of them in a few words: "Opus 5.5", "Cursor, not connected".
  [[nodiscard]] std::vector<ModelGroup> choices() const;
  [[nodiscard]] std::string tier_label(const std::string& tier) const;
  [[nodiscard]] std::string effective_model(const Model& m, const std::string& block) const;
  void set_auto(bool on);  // [agents] auto_approve in karkas.toml
  void set_agent_on(const char* role, bool on);  // [agents] tester / designer in karkas.toml (docs/adr/0093)
  // [agents] mode (ADR 0024): "api" or "mcp"; mode mcp writes the Claude Code subagents if missing.
  void set_mode(const std::string& mode);
  void fit_mcp_models();  // [mcp.*] maps fitted to the API ones (Claude tiers of the same strength)
  // Turns of agents waiting for their MCP client (read at most once a second).
  const std::vector<models::McpTurn>& mcp_waiting();
  // "This ticket was worked on by another AI (was); the agents now go to ..." (ADR 0081).
  [[nodiscard]] std::string other_ai_text(const std::string& was) const;

 private:
  // Async AI discovery + health check (ADR 0055).
  struct Scan {
    std::mutex mu;
    bool scanning = false;
    bool has_result = false;
    bool new_models = false;  // a client named its models
    models::DiscoveryResult result;
    models::AiHealth health;
    std::uint64_t serial = 0;
  };

  void read_offers();
  [[nodiscard]] std::vector<ModelGroup> client_choices() const;  // where the AIs of the user do the work (docs/adr/0131)

  State& s_;
  std::map<std::string, std::vector<models::ModelOffer>> offers_;  // by AI of the project
  std::vector<models::McpTurn> mcp_waiting_;
  double mcp_polled_ = -10.0;
  project::Config cfg_;  // karkas.toml of the project (models, levels, blocks, roles)
  std::string cfg_error_;
  std::shared_ptr<Scan> scan_ = std::make_shared<Scan>();  // shared with the thread that looks
  std::uint64_t scan_seen_ = 0;
  models::DiscoveryResult found_;
  models::AiHealth health_;
  bool scanning_ = false;
  bool scanned_ = false;
  std::string launch_now_;                   // who starts by itself here ("" = none): models::resolve_launch, ADR 0075, 0076
  std::vector<std::string> launch_clients_;  // the headless MCP clients ready for this project: models::launch_clients
  Said said_;
  Aside aside_;  // the looks; the last member, so it waits for them first
};

}  // namespace kk::gui
