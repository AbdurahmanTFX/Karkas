// The orchestrator chat: messages become karkas commands; a fake karkas stands in for the
// CLI (no models, no network).
#include <doctest/doctest.h>

#include <sys/stat.h>

#include "kk/gui/chat.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using gui::ChatEntry;
using gui::ChatMode;

namespace {

#ifndef _WIN32  // the fake karkas is a shell script (docs/adr/0046)
std::filesystem::path fake_cli(const test::TempDir& d, const std::string& body) {
  auto p = d.path() / "karkas";
  REQUIRE(base::write_file(p, "#!/bin/sh\n" + body));
  ::chmod(p.c_str(), 0755);
  return p;
}
#endif

std::vector<ChatEntry> of_kind(const std::vector<ChatEntry>& all, ChatEntry::Kind k) {
  std::vector<ChatEntry> out;
  for (const auto& e : all) {
    if (e.kind == k) out.push_back(e);
  }
  return out;
}

}  // namespace

TEST_CASE("chat: a message in block or ticket mode stays inside its block or goes to its ticket (ADR 0034)") {
  std::string err;
  gui::ChatScope block{gui::ChatScope::Kind::Block, "stream.ring"};
  gui::ChatScope ticket{gui::ChatScope::Kind::Ticket, "T-0003"};
  CHECK(gui::chat_command(ChatMode::Task, "add reset", &err, block) == std::vector<std::string>{"task", "--block", "stream.ring", "add reset"});
  CHECK(gui::chat_command(ChatMode::Bug, "drops frames", &err, block) ==
        std::vector<std::string>{"debug", "--block", "stream.ring", "drops frames"});
  CHECK(gui::chat_command(ChatMode::Task, " also on seek ", &err, ticket) ==
        std::vector<std::string>{"ticket", "run", "T-0003", "--note", "also on seek"});
  CHECK(gui::chat_command(ChatMode::Bug, "also on seek", &err, ticket) ==
        std::vector<std::string>{"ticket", "run", "T-0003", "--note", "also on seek"});
  // A /command is that command in any mode.
  CHECK(gui::chat_command(ChatMode::Task, "/approve C-0002", &err, block) == std::vector<std::string>{"approve", "C-0002"});
  CHECK(block.str() == "block stream.ring");
  CHECK(ticket.str() == "ticket T-0003");
  CHECK(gui::ChatScope{}.str().empty());
}

TEST_CASE("chat: several selected blocks and an agent called by name (ADR 0072)") {
  std::string err;
  using Args = std::vector<std::string>;
  gui::ChatScope blocks{gui::ChatScope::Kind::Block, "stream.ring, dsp"};
  gui::ChatScope ticket{gui::ChatScope::Kind::Ticket, "T-0003"};
  CHECK(gui::chat_command(ChatMode::Task, "add reset", &err, blocks) == Args{"task", "--block", "stream.ring, dsp", "add reset"});
  CHECK(gui::chat_command(ChatMode::Task, "/tester cover the \"overrun\"", &err, blocks) ==
        Args{"task", "--agent", "tester", "--block", "stream.ring, dsp", "cover the \"overrun\""});
  CHECK(gui::chat_command(ChatMode::Bug, "/worker drops frames", &err) == Args{"debug", "--agent", "worker", "drops frames"});
  CHECK(gui::chat_command(ChatMode::Task, "/архитектор раздели dsp", &err) == Args{"task", "--agent", "architect", "раздели dsp"});
  CHECK(gui::chat_command(ChatMode::Task, "/tester also on seek", &err, ticket) ==
        Args{"ticket", "run", "T-0003", "--agent", "tester", "--note", "also on seek"});
  CHECK(gui::chat_command(ChatMode::Task, "/tester", &err).empty());
  CHECK(base::contains(err, "say what the tester should do"));
  CHECK(gui::chat_command(ChatMode::Task, "/tester x", &err, {}, true).empty());
  CHECK(gui::named_agent("/test").agent.empty());  // a command of its own
  CHECK(gui::named_agent("tester").agent.empty());
  // What "/" offers: the agents first, nothing once the word is written.
  REQUIRE(gui::slash_items("/").size() > 3);
  CHECK(gui::slash_items("/")[0].word == "worker");
  REQUIRE(gui::slash_items("/te").size() == 2);
  CHECK(gui::slash_items("/te")[0].agent);
  REQUIRE(gui::slash_items("/no").size() == 1);  // where the work stands (ADR 0087)
  CHECK(gui::slash_items("/no")[0].word == "now");
  REQUIRE(gui::slash_items("/sp").size() == 1);  // the formulas (ADR 0095)
  CHECK(gui::slash_items("/sp")[0].word == "spec");
  CHECK(gui::chat_command(gui::ChatMode::Task, "/spec mark dsp.gain --dry-run", nullptr) == std::vector<std::string>{"spec", "mark", "dsp.gain", "--dry-run"});
  CHECK(gui::chat_command(gui::ChatMode::Task, "/now --decided \"one file\"", &err) == std::vector<std::string>{"now", "--decided", "one file"});
  CHECK(gui::slash_items("/tester cover").empty());
  CHECK(gui::slash_items("text").empty());
}

TEST_CASE("chat: a message is the karkas command a user would type (ADR 0019)") {
  std::string err;
  CHECK(gui::chat_command(ChatMode::Task, "  add a volume knob ", &err) == std::vector<std::string>{"task", "add a volume knob"});
  CHECK(gui::chat_command(ChatMode::Bug, "crackle after 10 s", &err) == std::vector<std::string>{"debug", "crackle after 10 s"});
  CHECK(gui::chat_command(ChatMode::Task, "/ticket run T-0003", &err) == std::vector<std::string>{"ticket", "run", "T-0003"});
  CHECK(gui::chat_command(ChatMode::Task, R"(/debug "no sound" --fact 'probe fill min=0')", &err) ==
        std::vector<std::string>{"debug", "no sound", "--fact", "probe fill min=0"});
  CHECK(gui::chat_command(ChatMode::Task, "/approve C-0002", &err) == std::vector<std::string>{"approve", "C-0002"});
  CHECK(gui::chat_command(ChatMode::Task, "   ", &err).empty());
  CHECK(gui::chat_command(ChatMode::Task, "/mcp", &err).empty());
  CHECK(base::contains(err, "the chat runs these commands"));
  CHECK(gui::chat_command(ChatMode::Task, "/", &err).empty());
  CHECK(gui::ticket_in("created T-0004") == "T-0004");
  CHECK(gui::ticket_in("@ticket T-0012 kind=bug") == "T-0012");
  CHECK(gui::ticket_in("orchestrator root -> stream") == "");
  CHECK(gui::changes_in("C-0002 needs human approval (karkas approve C-0002); see C-0003") ==
        std::vector<std::string>{"C-0002", "C-0003"});
}

TEST_CASE("chat: the words that let a client serve the agents (ADR 0075, 0076)") {
  CHECK(gui::is_serve_request("serve the karkas agents"));
  CHECK(gui::is_serve_request("  Serve the Karkas agents.\n"));
  CHECK(gui::is_serve_request("\"serve the karkas agents\""));
  CHECK(gui::is_serve_request("serve karkas agents"));
  CHECK(gui::is_serve_request("serve karkas turns"));
  CHECK(gui::is_serve_request("kk_agent_next"));
  CHECK(gui::is_serve_request("/serve"));
  CHECK_FALSE(gui::is_serve_request("serve the karkas agents in the docs"));
  CHECK_FALSE(gui::is_serve_request(""));
}

#ifndef _WIN32
TEST_CASE("chat: the yes to a client goes out while the command that waits for it runs, also for Antigravity (ADR 0075, 0076)") {
  test::TempDir d{"chat_serve"};
  auto root = d.path() / "proj";
  std::filesystem::create_directories(root / ".karkas");
  test::write(d / "claude", "#!/bin/sh\n");
  std::filesystem::permissions(d / "claude", std::filesystem::perms::owner_all);
  test::write(root / "karkas.toml", "[agents]\nmode = \"mcp\"\nlaunch = \"off\"\nlaunch_command = \"" + (d / "claude").string() + "\"\n");
  auto cli = fake_cli(d, "while [ ! -f \"$(dirname \"$0\")/proj/.karkas/mcp/client_allowed\" ]; do sleep 0.05; done\necho served\n");
  // The clients are looked for in a home of the test, never on this machine: Claude Code is the stand-in, Antigravity
  // is installed and holds the karkas server of this project.
  models::DiscoverOptions where;
  where.home = d.path() / "home";
  where.config_home = d.path() / "home" / ".config";
  where.probe_local = false;
  where.get_env = [](std::string_view) -> std::optional<std::string> { return std::nullopt; };
  bool agy_installed = false;
  where.find_exe = [&, claude = (d / "claude").string()](const std::string& n) {
    if (n == claude) return claude;
    return agy_installed && n == "agy" ? std::string("/usr/local/bin/agy") : std::string();
  };
  test::write(d.path() / "home" / ".gemini" / "config" / "mcp_config.json",
              R"({"mcpServers":{"karkas":{"command":"karkas","args":["--project",")" + root.string() + R"(","mcp","--client","agy"]}}})");
  const models::McpQueue queue(root / ".karkas" / "mcp");
  gui::Chat chat(root, cli, {});
  chat.set_discover(where);
  CHECK_FALSE(chat.send(ChatMode::Task, gui::kServeRequest));  // nothing waits: said so, and no task is made of it
  CHECK(of_kind(chat.entries(), ChatEntry::Kind::Info).size() == 1);
  CHECK(of_kind(chat.entries(), ChatEntry::Kind::User).empty());
  REQUIRE(chat.send(ChatMode::Task, "add a volume knob"));
  CHECK_FALSE(chat.send(ChatMode::Task, "another task"));  // one command at a time, as before
  // A turn of an IDE without a headless CLI (Cursor) cannot be started from here.
  models::McpTurn t;
  t.id = "A-001";
  t.run = "A.jsonl";
  t.role = "orchestrator";
  t.client = "cursor";
  t.ts = base::unix_now();
  REQUIRE(queue.put(t, "{}"));
  CHECK_FALSE(chat.send(ChatMode::Task, gui::kServeRequest));
  CHECK(base::contains(of_kind(chat.entries(), ChatEntry::Kind::Error).back().text, "Cursor"));
  // A turn of Antigravity while it is not installed: nobody to start, and the chat says whom it waits for.
  t.client = "agy";
  REQUIRE(queue.put(t, "{}"));
  CHECK_FALSE(chat.send(ChatMode::Task, gui::kServeRequest));
  CHECK(base::contains(of_kind(chat.entries(), ChatEntry::Kind::Error).back().text, "Antigravity"));
  // Installed: the yes starts it.
  agy_installed = true;
  CHECK(chat.busy());
  CHECK(chat.send(ChatMode::Task, gui::kServeRequest));
  CHECK(of_kind(chat.entries(), ChatEntry::Kind::Info).back().text == "Antigravity starts and answers the waiting agents");
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  auto results = of_kind(chat.entries(), ChatEntry::Kind::Result);
  REQUIRE(results.size() == 1);
  CHECK(base::trim(results[0].text) == "served");
}

TEST_CASE("chat: progress streams in, the result ends the command, the conversation is kept") {
  test::TempDir d{"chat"};
  auto root = d.path() / "proj";
  std::filesystem::create_directories(root / ".karkas");
  auto cli = fake_cli(d, "echo \"$@\" > \"$(dirname \"$0\")/args\"\n"
                         "echo '· created T-0007' >&2\n"
                         "echo '· orchestrator root -> stream' >&2\n"
                         "printf '@ticket T-0007 kind=feature\\nstatus  escalated\\nnote C-0001 needs human approval\\n'\n");
  {
    gui::Chat chat(root, cli, {});
    REQUIRE(chat.send(ChatMode::Task, "add a volume knob"));
    REQUIRE(chat.wait(std::chrono::seconds(10)));
    CHECK(base::trim(test::read(d.path() / "args")) == "--project " + root.string() + " task add a volume knob");
    auto all = chat.entries();
    REQUIRE(all.size() == 4);
    CHECK(all[0].kind == ChatEntry::Kind::User);
    CHECK(all[0].mode == "task");
    auto progress = of_kind(all, ChatEntry::Kind::Progress);
    REQUIRE(progress.size() == 2);
    CHECK(progress[1].text == "orchestrator root -> stream");
    CHECK(progress[1].ticket == "T-0007");
    auto result = of_kind(all, ChatEntry::Kind::Result);
    REQUIRE(result.size() == 1);
    CHECK(result[0].ticket == "T-0007");
    CHECK(base::contains(result[0].text, "status  escalated"));
    CHECK(chat.current_ticket() == "T-0007");
    // A message that is not a command the chat runs starts nothing.
    CHECK_FALSE(chat.send(ChatMode::Task, "/gui"));
    CHECK(of_kind(chat.entries(), ChatEntry::Kind::Error).size() == 1);
  }
  gui::Chat again(root, cli, {});
  CHECK(again.entries().size() == 6);
  again.clear();
  CHECK(again.entries().empty());
  CHECK_FALSE(std::filesystem::exists(root / ".karkas" / "chat.jsonl"));
}
#endif

#ifndef _WIN32
TEST_CASE("chat: the lines of an error the command prints are the error, not log lines under it") {
  // `karkas ticket run` names the schema errors that block the agents below its first line: the chat showed only
  // the first line in the error and hid the errors among the steps.
  test::TempDir d{"chat"};
  auto root = d.path() / "proj";
  std::filesystem::create_directories(root / ".karkas");
  auto cli = fake_cli(d, "echo '2026-12-17 20:10:01.000 info index: 10 blocks' >&2\n"
                         "printf 'karkas: error ticket: schema errors (E) block the agents; fix the cards:\\n"
                         "blocks/app/block.ksl:27:1: E E08 app: inv is not allowed in a entry block\\n' >&2\n"
                         "exit 1\n");
  gui::Chat chat(root, cli, {});
  REQUIRE(chat.send(ChatMode::Task, "/ticket run T-0001"));
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  auto errors = of_kind(chat.entries(), ChatEntry::Kind::Error);
  REQUIRE(errors.size() == 1);
  CHECK(errors[0].text == "error ticket: schema errors (E) block the agents; fix the cards:\n"
                          "blocks/app/block.ksl:27:1: E E08 app: inv is not allowed in a entry block");
  auto logs = of_kind(chat.entries(), ChatEntry::Kind::Log);
  REQUIRE(logs.size() == 1);
  CHECK(logs[0].text == "info index: 10 blocks");
}
#endif

#ifndef _WIN32
TEST_CASE("chat: Stop is Ctrl+C for the command, Kill ends its process group") {
  test::TempDir d{"chat"};
  auto root = d.path() / "proj";
  std::filesystem::create_directories(root / ".karkas");
  {
    auto cli = fake_cli(d, "trap 'echo \"karkas: T-0002 stopped by the user at stream; continue with: karkas ticket run T-0002\" >&2; exit 130' INT\n"
                           "echo '· created T-0002' >&2\n"
                           "sleep 30 &\nwait $!\n");
    gui::Chat chat(root, cli, {});
    REQUIRE(chat.send(ChatMode::Bug, "crackle"));
    for (int i = 0; i < 200 && chat.current_ticket().empty(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(chat.busy());
    chat.stop();
    CHECK(chat.stopping_for().has_value());
    REQUIRE(chat.wait(std::chrono::seconds(10)));
    auto info = of_kind(chat.entries(), ChatEntry::Kind::Info);
    REQUIRE(info.size() == 2);
    CHECK(base::contains(info[1].text, "continue with: karkas ticket run T-0002"));
    CHECK(of_kind(chat.entries(), ChatEntry::Kind::Error).empty());
  }
  {
    auto cli = fake_cli(d, "trap '' INT\nsleep 30 &\nwait $!\n");
    gui::Chat chat(root, cli, {});
    REQUIRE(chat.send(ChatMode::Task, "x"));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    chat.stop();
    CHECK_FALSE(chat.wait(std::chrono::milliseconds(500)));  // ignores SIGINT
    chat.kill();
    CHECK(chat.wait(std::chrono::seconds(5)));
  }
}
#endif

TEST_CASE("chat: in a notes project a message is a request to the notes assistant (ADR 0039)") {
  std::string err;
  gui::ChatScope note{gui::ChatScope::Kind::Block, "plan.start"};
  CHECK(gui::chat_command(ChatMode::Task, " допиши план ", &err, {}, true) == std::vector<std::string>{"notes", "допиши план"});
  CHECK(gui::chat_command(ChatMode::Bug, "свяжи", &err, note, true) == std::vector<std::string>{"notes", "--block", "plan.start", "свяжи"});
  CHECK(gui::chat_command(ChatMode::Task, "/proposal approve N-0001", &err, {}, true) ==
        std::vector<std::string>{"proposal", "approve", "N-0001"});
  CHECK(gui::chat_command(ChatMode::Task, "/notes \"что нового?\"", &err) == std::vector<std::string>{"notes", "что нового?"});
}

TEST_CASE("chat: a ticket worked on by an AI the agents no longer go to (ADR 0081)") {
  const std::string ticket = "@ticket T-0005\nkind    feature\nstatus  escalated\n--- trail\n"
                             "L1 worker       at=input model=mcp_opencode attempt=1 outcome=failed\n"
                             "L1 worker       at=input model=mcp_agy attempt=2 outcome=failed\n--- result\nstatus  escalated\n";
  CHECK(gui::last_ticket_model(ticket) == "mcp_agy");
  CHECK(gui::last_ticket_model("@ticket T-0001\nstatus  open\n").empty());
  project::Config cfg;
  cfg.agents_mode = "mcp";
  cfg.models["mcp_opencode"].provider = "mcp";
  cfg.models["mcp_agy"].provider = "mcp";
  cfg.roles = {{"orchestrator", "mcp_agy"}, {"worker", "mcp_agy"}};
  CHECK(gui::current_models(cfg) == std::vector<std::string>{"mcp_agy"});
  CHECK_FALSE(gui::ai_changed("mcp_agy", cfg));
  CHECK(gui::ai_changed("mcp_opencode", cfg));  // the roles went to Antigravity since
  CHECK_FALSE(gui::ai_changed("", cfg));         // no agent of it ran yet
  // A role in "auto" may go to any model of the mode: the ticket's model is still one of them.
  cfg.roles["worker"] = "auto";
  CHECK_FALSE(gui::ai_changed("mcp_opencode", cfg));
  cfg.agents_mode = "api";  // ...but not an MCP client when the agents call APIs
  CHECK(gui::ai_changed("mcp_opencode", cfg));
  // A model that is gone from karkas.toml is another AI whatever the roles say.
  cfg.models.erase("mcp_opencode");
  CHECK(gui::ai_changed("mcp_opencode", cfg));
}
