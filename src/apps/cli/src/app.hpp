#pragma once
// Shared pieces of the karkas CLI: context, output helpers, command registration.
#include <CLI/CLI.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/error.hpp"
#include "kk/project/config.hpp"

namespace kk::agents {
class Engine;
}

namespace kk::cli {

namespace fs = std::filesystem;

struct App {
  std::string project_opt;  // --project
  bool verbose = false;
  // Resolves the project root (from --project or by searching upwards).
  [[nodiscard]] fs::path root() const;
};

// Each command file provides a register function; main() calls them all.
using Register = std::function<void(CLI::App&, App&)>;
std::vector<Register>& registry();
struct AutoRegister {
  explicit AutoRegister(Register r) { registry().push_back(std::move(r)); }
};

// Exit with a message on stderr.
[[noreturn]] void die(const std::string& message, int code = 1);
void setup_logging(const App& app, const fs::path& project_root, bool mcp_mode);

// The list prices of Claude's models that [prices] does not name, for the chats of the main client (docs/adr/0088).
void add_list_prices(project::Config& cfg);
std::string standard_input();  // all of it: what Claude Code says to its hooks
// Ends the program where the AI of the user does the work (docs/adr/0123): no agent of Karkas starts there.
void needs_agents(App& app);

// The first Ctrl+C asks what runs to end (base::cancel_requested), a second one ends the program at once.
void stop_gently();

// For the AI that reads a block: that the user gave it to another one of theirs, and how it gets the work (docs/adr/0131); "" = nobody did.
std::string block_ai_text(const fs::path& root, const std::string& block);
// This Karkas was started by an AI that got a block: what it does is a part of the work of who handed it on. With the root also where the AI
// keeps its environment to itself.
bool is_handed();
bool is_handed(const fs::path& root);

// The engine of the agents over the project, stopped by Ctrl+C; and what a step of it said, or the end with its error.
// says_client: that in mode mcp a client starts by itself is said first, but not in a conversation (docs/adr/0098).
std::unique_ptr<agents::Engine> engine(App& app, bool says_client = true);
void out(const Result<std::string>& r);

// Brings what is new in the library of the internet when somebody is signed in to it, at most every ten minutes, and says in one line what
// was looked through: that library, or only the blocks on this computer and why (docs/adr/0118). The other one says it on stderr, once.
std::string fresh_library(const fs::path& root);
void say_fresh_library(const fs::path& root);

// The code analyzer of the program.
analysis::ICodeAnalyzer* analyzer();
// Opens the project index and brings it up to date (incremental).
std::unique_ptr<analysis::Index> open_index(const fs::path& root, bool update = true, bool full = false);

}  // namespace kk::cli
