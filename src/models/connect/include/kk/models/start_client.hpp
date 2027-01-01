#pragma once
// An AI of this computer opened for a person: its own chat, in the folder of the project (docs/adr/0130). Nothing is read from it, nothing ends it:
// what it does comes to Karkas over the MCP server it starts by itself.
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/editor.hpp"
#include "kk/base/error.hpp"
#include "kk/models/discover.hpp"

namespace kk::models {

struct StartWish {
  std::filesystem::path folder;
  std::string model, effort;  // "" = what the AI runs by itself
  std::string task;           // its first message, "" = an empty chat
};

struct ClientStart {
  std::vector<std::string> argv;  // empty: it has no program here
  bool terminal = true;           // false: a window of its own (Cursor)
  bool takes_task = true;         // false: the person gives it the task
  bool takes_model = true;        // false: the person chooses the model in it
};
ClientStart client_start(const DiscoveredClient& client, const StartWish& wish);

// The same without a person: it does the task in the folder, changes files there and says at its end what it did (docs/adr/0131). Empty: this AI
// works only with somebody in front of it.
std::vector<std::string> client_work(const DiscoveredClient& client, const StartWish& wish);

struct Started {
  std::string shown;  // what was started, as a person would type it
  bool takes_task = true, takes_model = true;
};
// An error says what to do by hand, with the command.
Result<Started> start_client(const DiscoveredClient& client, const StartWish& wish, const base::EditorLookup& lookup = base::system_editor_lookup());

}  // namespace kk::models
