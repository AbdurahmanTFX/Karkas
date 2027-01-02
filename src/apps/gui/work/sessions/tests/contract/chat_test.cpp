// The orchestrator chat: messages become karkas commands; a fake karkas stands in for the
// CLI (no models, no network).
#include <doctest/doctest.h>

#include <sys/stat.h>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "kk/gui/chat.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/mcp_queue.hpp"
#include "kk/project/config.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using gui::ChatEntry;
using Args = std::vector<std::string>;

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

Args texts(const std::vector<gui::Chat::Waiting>& all) {
  Args out;
  for (const auto& w : all) out.push_back(w.text);
  return out;
}

}  // namespace

TEST_CASE("chat: what is written goes to the assistant, with the blocks or the ticket it is about (ADR 0098)") {
  std::string err;
  const gui::ChatScope blocks{gui::ChatScope::Kind::Block, "stream.ring, dsp"};
  const gui::ChatScope ticket{gui::ChatScope::Kind::Ticket, "T-0003"};
  CHECK(gui::chat_command("  привет ", &err) == Args{"talk", "--recorded", "--", "привет"});
  CHECK(gui::chat_command("add reset", &err, blocks) == Args{"talk", "--recorded", "--block", "stream.ring, dsp", "--", "add reset"});
  CHECK(gui::chat_command("also on seek", &err, ticket) == Args{"talk", "--recorded", "--ticket", "T-0003", "--", "also on seek"});
  CHECK(gui::chat_command("допиши план", &err, blocks, true) == Args{"talk", "--recorded", "--block", "stream.ring, dsp", "--", "допиши план"});
  CHECK(gui::chat_command("/home/me/a.wav does not play", &err) == Args{"talk", "--recorded", "--", "/home/me/a.wav does not play"});
  CHECK(gui::chat_command("--help me", &err) == Args{"talk", "--recorded", "--", "--help me"});
  CHECK(gui::chat_command("   ", &err).empty());
  CHECK(blocks.str() == "block stream.ring, dsp");
  CHECK(ticket.str() == "ticket T-0003");
  CHECK(gui::ChatScope{}.str().empty());
}

TEST_CASE("chat: several selected blocks and an agent called by name (ADR 0072)") {
  std::string err;
  gui::ChatScope blocks{gui::ChatScope::Kind::Block, "stream.ring, dsp"};
  gui::ChatScope ticket{gui::ChatScope::Kind::Ticket, "T-0003"};
  CHECK(gui::chat_command("/tester cover the \"overrun\"", &err, blocks) ==
        Args{"task", "--agent", "tester", "--block", "stream.ring, dsp", "cover the \"overrun\""});
  CHECK(gui::chat_command("/архитектор раздели dsp", &err) == Args{"task", "--agent", "architect", "раздели dsp"});
  CHECK(gui::chat_command("/tester also on seek", &err, ticket) == Args{"ticket", "run", "T-0003", "--agent", "tester", "--note", "also on seek"});
  CHECK(gui::chat_command("/tester", &err).empty());
  CHECK(base::contains(err, "say what the tester should do"));
  CHECK(gui::chat_command("/tester x", &err, {}, true).empty());
  CHECK(gui::named_agent("/test").agent.empty());  // a command of its own
  CHECK(gui::named_agent("tester").agent.empty());
  // What "/" offers: the agents first, nothing once the word is written.
  REQUIRE(gui::slash_items("/").size() > 3);
  CHECK(gui::slash_items("/")[0].word == "worker");
  REQUIRE(gui::slash_items("/tes").size() == 2);
  CHECK(gui::slash_items("/tes")[0].agent);
  REQUIRE(gui::slash_items("/no").size() == 1);  // where the work stands (ADR 0087)
  CHECK(gui::slash_items("/no")[0].word == "now");
  REQUIRE(gui::slash_items("/sp").size() == 1);  // the formulas (ADR 0095)
  CHECK(gui::slash_items("/sp")[0].word == "spec");
  CHECK(gui::chat_command("/spec mark dsp.gain --dry-run", nullptr) == Args{"spec", "mark", "dsp.gain", "--dry-run"});
  CHECK(gui::chat_command("/now --decided \"one file\"", &err) == Args{"now", "--decided", "one file"});
  CHECK(gui::slash_items("/tester cover").empty());
  CHECK(gui::slash_items("text").empty());
}

TEST_CASE("chat: a word after the slash is the karkas command a user would type (ADR 0019)") {
  std::string err;
  const gui::ChatScope block{gui::ChatScope::Kind::Block, "stream.ring"};
  CHECK(gui::chat_command("/ticket run T-0003", &err) == Args{"ticket", "run", "T-0003"});
  CHECK(gui::chat_command("/approve C-0002", &err, block) == Args{"approve", "C-0002"});  // whatever the message is about
  // A request for the agents at once, without the assistant: the words as they are, inside the selected blocks.
  CHECK(gui::chat_command("/task add a \"volume\" knob", &err) == Args{"task", "--", "add a \"volume\" knob"});
  CHECK(gui::chat_command("/debug it crackles after 10 s", &err, block) == Args{"debug", "--block", "stream.ring", "--", "it crackles after 10 s"});
  CHECK(gui::chat_command(R"(/debug "no sound" --fact 'probe fill min=0')", &err) == Args{"debug", "no sound", "--fact", "probe fill min=0"});
  CHECK(gui::chat_command("/task", &err).empty());
  CHECK(base::contains(err, "say what should be done"));
  REQUIRE(gui::slash_items("/ta").size() == 1);
  CHECK(gui::slash_items("/ta")[0].word == "task");
  CHECK(gui::chat_command("/mcp", &err).empty());
  CHECK(base::contains(err, "the chat runs these commands"));
  CHECK(gui::chat_command("/", &err).empty());
  CHECK(gui::ticket_in("created T-0004") == "T-0004");
  CHECK(gui::ticket_in("@ticket T-0012 kind=bug") == "T-0012");
  CHECK(gui::ticket_in("orchestrator root -> stream") == "");
  CHECK(gui::changes_in("C-0002 needs human approval (karkas approve C-0002); see C-0003") == Args{"C-0002", "C-0003"});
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
  CHECK_FALSE(chat.send(gui::kServeRequest));  // nothing waits: said so, and no task is made of it
  CHECK(of_kind(chat.entries(), ChatEntry::Kind::Info).size() == 1);
  CHECK(of_kind(chat.entries(), ChatEntry::Kind::User).empty());
  REQUIRE(chat.send("add a volume knob"));
  // A turn of an IDE without a headless CLI (Cursor) cannot be started from here.
  models::McpTurn t;
  t.id = "A-001";
  t.run = "A.jsonl";
  t.role = "orchestrator";
  t.client = "cursor";
  t.ts = base::unix_now();
  REQUIRE(queue.put(t, "{}"));
  CHECK_FALSE(chat.send(gui::kServeRequest));
  CHECK(base::contains(of_kind(chat.entries(), ChatEntry::Kind::Error).back().text, "Cursor"));
  // A turn of Antigravity while it is not installed: nobody to start, and the chat says whom it waits for.
  t.client = "agy";
  REQUIRE(queue.put(t, "{}"));
  CHECK_FALSE(chat.send(gui::kServeRequest));
  CHECK(base::contains(of_kind(chat.entries(), ChatEntry::Kind::Error).back().text, "Antigravity"));
  // Installed: the yes starts it.
  agy_installed = true;
  CHECK(chat.busy());
  CHECK(chat.send(gui::kServeRequest));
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
    REQUIRE(chat.send("/task add a volume knob"));
    REQUIRE(chat.wait(std::chrono::seconds(10)));
    CHECK(base::trim(test::read(d.path() / "args")) == "--project " + root.string() + " task -- add a volume knob");
    auto all = chat.entries();
    REQUIRE(all.size() == 4);
    CHECK(all[0].kind == ChatEntry::Kind::User);
    CHECK(all[0].mode == "task");  // the words, and that they went to the agents
    CHECK(all[0].text == "add a volume knob");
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
    CHECK_FALSE(chat.send("/gui"));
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
  REQUIRE(chat.send("/ticket run T-0001"));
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
    REQUIRE(chat.send("/debug crackle"));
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
    REQUIRE(chat.send("/task x"));
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    chat.stop();
    CHECK_FALSE(chat.wait(std::chrono::milliseconds(500)));  // ignores SIGINT
    chat.kill();
    CHECK(chat.wait(std::chrono::seconds(5)));
  }
}
#endif

#ifndef _WIN32
TEST_CASE("chat: the assistant talks: its words come as they are said, its answer when it is whole (ADR 0098)") {
  test::TempDir d{"chat"};
  const auto root = d.path() / "proj";
  std::filesystem::create_directories(root / ".karkas");
  // The answer, then a session that takes its time to end.
  auto cli = fake_cli(d, "printf '%s\\n' '» \"I look.\\nOnce.\"' >&2\n"  // echo of some shells makes a line of \\n
                         "echo '· created T-0007' >&2\n"
                         "printf 'It is **done**, see T-0009.\n'\n"
                         "exec 1>/dev/null\n"
                         "while [ ! -f \"$(dirname \"$0\")/go\" ]; do sleep 0.05; done\n");
  gui::Chat chat(root, cli, {});
  REQUIRE(chat.send("could you? C-0001", {gui::ChatScope::Kind::Block, "stream"}));
  CHECK(chat.busy());
  for (int i = 0; i < 400 && chat.busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  CHECK_FALSE(chat.busy());  // answered, though the program still ends its session
  CHECK_FALSE(chat.wait(std::chrono::milliseconds(100)));
  auto all = chat.entries();
  REQUIRE(all.size() == 4);
  CHECK(all[0].mode == "talk");
  CHECK(all[0].scope == "block stream");
  CHECK(all[1].kind == ChatEntry::Kind::Said);
  CHECK(all[1].text == "I look.\nOnce.");
  CHECK(all[2].kind == ChatEntry::Kind::Progress);
  CHECK(all[3].kind == ChatEntry::Kind::Result);
  CHECK(all[3].mode == "talk");
  CHECK(all[3].text == "It is **done**, see T-0009.");
  CHECK(all[3].ticket == "T-0007");  // the one it had worked on, not one it mentions
  // The next message waits for the end of that session, then it goes out by itself.
  REQUIRE(chat.send("and now?"));
  CHECK(texts(chat.waiting()) == Args{"and now?"});
  chat.tick();
  CHECK(chat.entries().size() == 4);
  test::write(d / "go", "");
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  CHECK(chat.entries().size() == 4);  // the end of an answered message says nothing more
  chat.tick();
  CHECK(chat.waiting().empty());
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  CHECK(chat.entries().size() == 8);
  gui::Chat again(root, cli, {});
  CHECK(again.entries() == chat.entries());
}

TEST_CASE("chat: the steps before an answer stand before it, however many there are (ADR 0098)") {
  test::TempDir d{"chat"};
  const auto root = d.path() / "proj";
  std::filesystem::create_directories(root / ".karkas");
  auto cli = fake_cli(d, "i=0\nwhile [ $i -lt 900 ]; do echo \"· step $i of a long piece of work\"; i=$((i+1)); done >&2\necho \"The end.\"\n");
  gui::Chat chat(root, cli, {});
  REQUIRE(chat.send("do it all"));
  REQUIRE(chat.wait(std::chrono::seconds(20)));
  const auto all = chat.entries();
  REQUIRE(all.size() == 902);
  CHECK(all.back().kind == ChatEntry::Kind::Result);
  CHECK(all.back().text == "The end.");
}

TEST_CASE("chat: what is written while the assistant works waits its turn and can be taken back (ADR 0098)") {
  test::TempDir d{"chat"};
  const auto root = d.path() / "proj";
  std::filesystem::create_directories(root / ".karkas");
  auto cli = fake_cli(d, "while [ ! -f \"$(dirname \"$0\")/go\" ]; do sleep 0.05; done\necho ok\n");
  gui::Chat chat(root, cli, {});
  REQUIRE(chat.send("first"));
  REQUIRE(chat.send("second"));
  REQUIRE(chat.send("a mistake"));
  REQUIRE(chat.send("/check"));
  CHECK_FALSE(chat.send("  "));
  CHECK(texts(chat.waiting()) == Args{"second", "a mistake", "/check"});
  CHECK(chat.has("first"));
  CHECK(chat.has(" /check\n"));
  CHECK_FALSE(chat.has("a mista"));
  CHECK(chat.take_back(1) == "a mistake");
  CHECK_FALSE(chat.has("a mistake"));
  CHECK(chat.take_back(7).empty());
  chat.tick();  // the first still works
  CHECK(chat.entries().size() == 1);
  test::write(d / "go", "");
  for (int i = 0; i < 2; ++i) {
    REQUIRE(chat.wait(std::chrono::seconds(10)));
    chat.tick();
  }
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  std::vector<std::string> said;
  for (const auto& e : of_kind(chat.entries(), ChatEntry::Kind::User)) said.push_back(e.text + " " + e.mode);
  CHECK(said == Args{"first talk", "second talk", "/check command"});
  CHECK_FALSE(chat.has("/check"));  // it is done
}

TEST_CASE("chat: what waited when the window closed is there in the next one and goes out when the human says so (ADR 0099)") {
  test::TempDir d{"chat"};
  const auto root = d.path() / "proj";
  const auto kept = root / ".karkas/cache/unsent.json";
  std::filesystem::create_directories(root / ".karkas");
  auto cli = fake_cli(d, "printf '%s ' \"$@\" >> \"$(dirname \"$0\")/args\"\nwhile [ ! -f \"$(dirname \"$0\")/go\" ]; do sleep 0.05; done\necho ok\n");
  {
    gui::Chat chat(root, cli, {});
    REQUIRE(chat.send("first"));
    REQUIRE(chat.send("second", {gui::ChatScope::Kind::Ticket, "T-0003"}));
    REQUIRE(chat.approve("C-0002", "I approve C-0002", {gui::ChatScope::Kind::Block, "mix"}));
    CHECK_FALSE(chat.waiting()[0].held);
  }  // the first is stopped
  test::write(d / "go", "");
  std::filesystem::remove(d / "args");
  gui::Chat chat(root, cli, {});
  CHECK(texts(chat.waiting()) == Args{"second", "I approve C-0002"});
  CHECK(chat.waiting()[0].held);
  CHECK(chat.waiting()[1].held);
  chat.tick();  // nothing goes out by itself: it may be days later
  CHECK_FALSE(chat.busy());
  CHECK(chat.waiting().size() == 2);
  // What is written now does not wait for them.
  REQUIRE(chat.send("third"));
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  chat.let_go(1);
  chat.let_go(7);
  chat.tick();
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  const auto to = "--project " + root.string() + " talk --recorded ";
  CHECK(test::read(d / "args") == to + "-- third " + to + "--approve C-0002 --block mix -- I approve C-0002 ");
  CHECK(base::contains(test::read(kept), "T-0003"));
  CHECK(chat.take_back(0) == "second");
  CHECK_FALSE(std::filesystem::exists(kept));
}

TEST_CASE("chat: what waits in another window that is open is not touched (ADR 0099)") {
  test::TempDir d{"chat"};
  const auto root = d.path() / "proj";
  const auto kept = root / ".karkas/cache/unsent.json";
  test::write(kept, R"([{"window": 1, "text": "of the other"}, {"window": 0, "text": "of one that is gone"}, "?"])");  // 1 always lives
  auto cli = fake_cli(d, "echo ok\n");
  gui::Chat chat(root, cli, {});
  CHECK(texts(chat.waiting()) == Args{"of one that is gone"});
  chat.clear();
  CHECK(chat.waiting().empty());
  CHECK(base::contains(test::read(kept), "of the other"));
  CHECK_FALSE(base::contains(test::read(kept), "gone"));
}

TEST_CASE("chat: two windows that keep what waits in the same moment lose nothing (ADR 0099)") {
  test::TempDir d{"chat"};
  const auto root = d.path() / "proj";
  const auto kept = root / ".karkas/cache/unsent.json";
  std::filesystem::create_directories(root / ".karkas");
  auto cli = fake_cli(d, "while [ ! -f \"$(dirname \"$0\")/go\" ]; do sleep 0.05; done\necho ok\n");
  gui::Chat chat(root, cli, {});
  REQUIRE(chat.send("first"));
  std::thread waits;
  {
    // The other window has read the file and is about to write it.
    const base::FileLock other(root / ".karkas/cache/unsent.lock");
    waits = std::thread([&] { (void)chat.send("second"); });
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    test::write(kept, R"([{"window": 1, "text": "of the other"}])");
  }
  waits.join();
  CHECK(base::contains(test::read(kept), "of the other"));
  CHECK(base::contains(test::read(kept), "second"));
  test::write(d / "go", "");
  REQUIRE(chat.wait(std::chrono::seconds(10)));
}

TEST_CASE("chat: the yes of a button goes to the assistant with what it approves (ADR 0098)") {
  test::TempDir d{"chat"};
  const auto root = d.path() / "proj";
  std::filesystem::create_directories(root / ".karkas");
  auto cli = fake_cli(d, "printf '%s ' \"$@\" >> \"$(dirname \"$0\")/args\"\necho ok\n");
  gui::Chat chat(root, cli, {});
  REQUIRE(chat.send("first"));
  REQUIRE(chat.approve("C-0002", "I approve C-0002", {gui::ChatScope::Kind::Block, "mix"}));  // it waits its turn like a message
  CHECK(texts(chat.waiting()) == Args{"I approve C-0002"});
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  chat.tick();
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  const auto to = "--project " + root.string() + " talk --recorded ";
  CHECK(test::read(d / "args") == to + "-- first " + to + "--approve C-0002 --block mix -- I approve C-0002 ");
  const auto said = of_kind(chat.entries(), ChatEntry::Kind::User);
  REQUIRE(said.size() == 2);
  CHECK(said[1].text == "I approve C-0002");
  CHECK(said[1].mode == "talk");
  CHECK(said[1].scope == "block mix");
}

TEST_CASE("chat: a stopped answer says so once (ADR 0098)") {
  test::TempDir d{"chat"};
  const auto root = d.path() / "proj";
  std::filesystem::create_directories(root / ".karkas");
  auto cli = fake_cli(d, "trap 'echo \"karkas: stopped\" >&2; exit 130' INT\nsleep 30 &\nwait $!\n");
  gui::Chat chat(root, cli, {});
  REQUIRE(chat.send("tell me a long story"));
  std::this_thread::sleep_for(std::chrono::milliseconds(200));
  chat.stop();
  REQUIRE(chat.wait(std::chrono::seconds(10)));
  const auto all = chat.entries();
  REQUIRE(all.size() == 2);
  CHECK(all[1].kind == ChatEntry::Kind::Info);
  CHECK(all[1].text == "stopped");
}
#endif

TEST_CASE("chat: two tabs of one project have one conversation: a tab that comes to the front reads what the other one said (ADR 0111)") {
  const test::TempDir d{"chat"};
  gui::Chat one(d.path(), "karkas", {}), two(d.path(), "karkas", {});
  REQUIRE(project::add_to_conversation(d.path(), {.kind = ChatEntry::Kind::User, .text = "how does it start"}));
  one.look_again();
  REQUIRE(one.entries().size() == 1);
  CHECK(one.entries()[0].text == "how does it start");
  CHECK(two.entries().empty());
  two.look_again();
  CHECK(two.entries().size() == 1);
}

TEST_CASE("chat: the commands of a notes project (ADR 0039)") {
  std::string err;
  CHECK(gui::chat_command("/proposal approve N-0001", &err, {}, true) == Args{"proposal", "approve", "N-0001"});
  CHECK(gui::chat_command("/notes \"что нового?\"", &err) == Args{"notes", "что нового?"});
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
