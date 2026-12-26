#pragma once
// The AI pages of the project window (ADR 0011, 0024, 0055, 0082): connections, who works on which level, MCP clients, and the
// form of one AI.
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/gui/worker.hpp"
#include "kk/models/clients.hpp"

namespace kk::gui {

class AiLink;
class State;

class AiPages {
 public:
  AiPages(State& s, AiLink& ai) : s_(s), ai_(ai) {}

  void poll();                // each frame: the models a server was asked for
  void draw(const Model* m);  // the page State::shown.page names
  void draw_form();           // the AI being added or changed, instead of the page
  [[nodiscard]] bool fetching_models() const { return api_fetching_; }
  [[nodiscard]] bool editing() const { return !api_edit_.empty(); }

 private:
  struct ModelFetch {
    std::mutex mu;
    bool done = false;
    std::vector<std::string> models;
    std::string error;
  };
  // Karkas Hub login by device code, run on a thread (docs/adr/0062).
  struct HubLogin {
    std::mutex mu;
    bool waiting = false;
    std::string user_code, verify_url, message;
  };
  void connections();
  void karkas_ai();  // login, account and "schema by Karkas AI" (docs/adr/0062)
  void start_hub_login(const std::string& hub);
  void levels(const Model* m);
  void clients();
  void fetch_models();
  void ask(std::function<Result<std::vector<std::string>>()> models_of);  // on a thread of its own; poll() takes the answer
  void start_edit(const std::string& tier);  // "+" = a new AI (API or MCP)

  State& s_;
  AiLink& ai_;
  std::string api_edit_;  // API being edited ("" none, "+" new)
  char name_[32] = {};
  char model_[96] = {};
  char url_[160] = {};
  char env_[64] = {};
  char mcp_client_[32] = {};
  std::string effort_;  // how much it thinks, "" = as it does by itself (docs/adr/0109)
  int provider_ = 1;    // 0 = anthropic, 1 = openai_compat, 2 = mcp
  int preset_idx_ = 0;  // 0 = Custom, 1..N = models::provider_presets()
  std::vector<std::string> live_models_;
  std::vector<models::ModelOffer> offers_;  // the models of the client `offers_of_`, read anew when it named `offers_at_` of them
  std::string offers_of_ = "?";
  std::size_t offers_at_ = 0;
  std::string fetch_msg_;
  bool api_fetching_ = false;
  std::shared_ptr<ModelFetch> api_fetch_;
  std::shared_ptr<HubLogin> hub_login_ = std::make_shared<HubLogin>();
  bool show_all_ = false;
  int extra_levels_ = 0;
};

}  // namespace kk::gui
