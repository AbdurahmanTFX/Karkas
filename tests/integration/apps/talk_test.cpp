// karkas talk as a person and the window give it (docs/adr/0098): the program itself runs, a server on this machine stands in for the AI.
#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/conversation.hpp"
#include "kk/test/ai_server.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using base::contains;
using nlohmann::json;

#ifndef _WIN32
namespace {

using Line = project::ConversationLine;
using Kind = Line::Kind;

struct Chat {
  const test::OwnAgents on;  // the chat of the window is theirs (docs/adr/0128)
  Chat() { test::write(p / "karkas.toml", ai.config()); }
  struct Said {
    std::string out, err;
    int code = 0;
    bool stopped = false;
  };
  // karkas <args> in the project; `args` as a shell has them. stop: when the human has enough of it.
  Said karkas(const std::string& args, const std::function<bool()>& stop = {}) const {
    base::RunOptions o;
    o.argv = base::shell_argv(std::string("exec '") + KK_KARKAS + "' " + args + " 2> .karkas/err");
    o.cwd = p.path();
    o.env = {{"XDG_CONFIG_HOME", (p / "nobody").string()}};  // whoever runs the tests may be signed in to the library
    test::OwnAgents::hand_on(o.env);
    o.timeout = std::chrono::seconds(100);
    o.stop = stop;
    std::filesystem::create_directories(p / ".karkas");
    const auto r = base::run(o);
    REQUIRE(r);
    return {.out = r->output, .err = test::read(p / ".karkas/err"), .code = r->exit_code, .stopped = r->stopped};
  }
  // All the text of a request.
  [[nodiscard]] std::string request(std::size_t i) const {
    const auto all = ai.requests();
    REQUIRE(i < all.size());
    std::string out;
    for (const auto& m : all[i].at("messages")) out += m.value("role", "") + ": " + (m.at("content").is_string() ? m["content"].get<std::string>() : m["content"].dump()) + "\n";
    return out;
  }
  [[nodiscard]] std::vector<Line> record() const { return project::load_conversation(p.path()); }
  [[nodiscard]] bool has_tickets() const { return std::filesystem::exists(p / ".karkas/tickets/T-0001.ksl"); }

  test::FixtureCopy p{"wavkit"};
  test::AiServer ai;
};

}  // namespace

TEST_CASE("talk: the assistant looks for a ready block in the library, and hears what was looked through (ADR 0118)") {
  Chat c;
  c.ai.calls("kk_shop", {{"words", "sign in"}});
  c.ai.says("There is one: login.");
  const auto r = c.karkas("talk 'is there a ready block to sign in?'");
  REQUIRE_MESSAGE(r.code == 0, r.err);
  CHECK(contains(c.ai.requests().at(0).at("tools").dump(), "\"kk_shop\""));
  const auto found = c.request(1);
  CHECK_MESSAGE(contains(found, "opens a session for the right name"), found);
  CHECK_MESSAGE(contains(found, "nobody is signed in to the one in the internet"), found);
}

TEST_CASE("talk: karkas talk answers, looks things up and remembers, and starts nothing by itself (ADR 0098)") {
  Chat c;
  c.ai.says("Hello! What shall we do?");
  const auto hello = c.karkas("talk hello");
  REQUIRE_MESSAGE(hello.code == 0, hello.err);
  CHECK(hello.out == "Hello! What shall we do?\n");
  CHECK(contains(hello.err, "stand-in"));  // which AI it was, and what it took
  CHECK_FALSE(c.has_tickets());

  c.ai.calls("kk_view", {{"block", "stream.ring"}}, "I look at the ring.");
  c.ai.calls("kk_command", {{"args", {"now"}}});
  c.ai.calls("kk_command", {{"args", {"check", "--no-such-option"}}});
  c.ai.says("It is a ring buffer.");
  const auto ring = c.karkas("talk 'what is the ring?' --block stream.ring");
  REQUIRE_MESSAGE(ring.code == 0, ring.err);
  CHECK(ring.out == "It is a ring buffer.\n");
  CHECK(contains(ring.err, "I look at the ring.\n"));
  CHECK(contains(ring.err, "kk_view stream.ring"));
  REQUIRE(c.ai.requests().size() == 5);
  const auto asked = c.request(1);
  CHECK(contains(asked, "\nhello\nassistant: Hello! What shall we do?\n"));
  CHECK(contains(asked, "The human selected the block stream.ring"));
  CHECK(contains(c.request(2), "tool: @view stream.ring"));
  CHECK(contains(c.request(3), "tool: @now wavkit"));
  CHECK(contains(c.request(4), "exit code"));
  CHECK_FALSE(c.has_tickets());
  std::vector<Line> want = {{.kind = Kind::User, .text = "hello", .mode = "talk"},
                            {.kind = Kind::Result, .text = "Hello! What shall we do?", .mode = "talk"},
                            {.kind = Kind::User, .text = "what is the ring?", .mode = "talk", .scope = "block stream.ring"},
                            {.kind = Kind::Said, .text = "I look at the ring.", .mode = "talk"},
                            {.kind = Kind::Result, .text = "It is a ring buffer.", .mode = "talk"}};
  auto record = c.record();
  for (auto& l : record) l.ts = 0;
  CHECK(record == want);

  c.ai.says("There is no such ticket.");
  REQUIRE(c.karkas("talk 'what about it?' --ticket T-0001").code == 0);
  REQUIRE(c.record().size() == 7);
  CHECK(c.record()[5].scope == "ticket T-0001");  // as the window writes it
}

TEST_CASE("talk: the window writes the conversation itself and gets every line apart (ADR 0098)") {
  Chat c;
  for (const Line& l : {Line{.kind = Kind::User, .text = "first", .mode = "talk"}, Line{.kind = Kind::Result, .text = "One.", .mode = "talk"},
                        Line{.kind = Kind::User, .text = "second", .mode = "talk"}}) {
    REQUIRE(project::add_to_conversation(c.p.path(), l));
  }
  c.ai.calls("kk_now", json::object(), "Two lines\nof words.");
  c.ai.says("Two.");
  const auto r = c.karkas("talk --recorded second");
  REQUIRE_MESSAGE(r.code == 0, r.err);
  CHECK(r.out == "Two.\n");
  CHECK_MESSAGE(contains(r.err, "» \"Two lines\\nof words.\"\n"), r.err);
  CHECK(c.record().size() == 3);  // nothing twice
  const auto asked = c.request(0);
  CHECK(contains(asked, "\nfirst\nassistant: One.\n"));
  CHECK(asked.find("second") == asked.rfind("second"));
}

TEST_CASE("talk: what is approved with a message is approved before the AI is asked (ADR 0098)") {
  Chat c;
  const auto card = c.p / "blocks/mix/block.ksl";
  test::write(c.p / ".karkas/changes/C-0001.ksl", "@change C-0001\nfrom    mcp\nreason  it was not said\nstatus  pending\n--- diff\n~ @block mix\n+ inv quiet when nothing plays\n");
  const auto r = c.karkas("talk 'yes, take it' --approve C-0001");  // the AI has nothing to say
  CHECK(r.code == 1);
  CHECK_MESSAGE(contains(r.err, "C-0001 approved"), r.err);
  CHECK_MESSAGE(contains(r.err, "next: karkas expand mix"), r.err);
  CHECK(contains(test::read(card), "quiet when nothing plays"));
  CHECK(contains(c.request(0), "The human approved C-0001 with this message"));
}

TEST_CASE("talk: a client that starts by itself answers, and nobody hears how it is started (ADR 0098)") {
  Chat c;
  // It is started for one run and answers its first turn, as Claude Code does with kk_agent_act.
  test::write(c.p / "client.sh", R"(cd "$1/.karkas/mcp/turns" || exit 1
answer="${2%.jsonl}-001.resp.json"
echo '{"text":"Hello from a client!","calls":[]}' > "$answer.new" && mv "$answer.new" "$answer"
)");
  const auto mode = [&](const std::string& launch) {
    test::write(c.p / "karkas.toml", c.ai.config() + "\n[agents]\nmode = \"mcp\"\nlaunch = \"" + launch + "\"\nlaunch_template = \"sh '" + (c.p / "client.sh").string() + "' '{project}' {run}\"\n");
  };
  mode("custom");
  const auto r = c.karkas("talk hello");
  REQUIRE_MESSAGE(r.code == 0, r.err);
  CHECK(r.out == "Hello from a client!\n");
  CHECK_FALSE_MESSAGE(contains(r.err, "mode mcp"), r.err);
  CHECK(c.ai.requests().empty());
  // Where none starts, somebody has to serve the turn: that is said.
  mode("off");
  const auto waits = c.karkas("talk hello", [&] { return contains(test::read(c.p / ".karkas/err"), "wait for an MCP client"); });
  CHECK_MESSAGE(waits.stopped, waits.err);
}

TEST_CASE("talk: an AI that fails is said and kept, a stop ends the wait for it (ADR 0098)") {
  Chat c;
  const auto failed = c.karkas("talk hello");  // the server has nothing to say
  CHECK(failed.code == 1);
  CHECK(failed.out.empty());
  CHECK_MESSAGE(contains(failed.err, "nothing left to say"), failed.err);
  REQUIRE(c.record().size() == 2);
  CHECK(c.record()[1].kind == Kind::Error);
  CHECK(contains(c.record()[1].text, "nothing left to say"));

  c.ai.keeps_silent();
  const auto before = c.ai.requests().size();
  const auto from = std::chrono::steady_clock::now();
  const auto r = c.karkas("talk 'are you there?'", [&] { return c.ai.requests().size() > before; });
  CHECK(r.stopped);
  CHECK(r.code == 130);
  CHECK_MESSAGE(contains(r.err, "stopped"), r.err);
  CHECK(std::chrono::steady_clock::now() - from < std::chrono::seconds(60));
}

TEST_CASE("talk: a stop reaches the command the assistant runs, which ends in order (ADR 0098)") {
  Chat c;
  c.ai.calls("kk_command", {{"args", {"ask", "stream.ring", "is it empty?"}}});
  c.ai.keeps_silent();  // the agent of `karkas ask` waits for its AI
  const auto r = c.karkas("talk 'ask the ring'", [&] { return c.ai.requests().size() > 1; });
  CHECK(r.stopped);
  CHECK(r.code == 130);
  // The command finished its journal: a run that was killed has no end in it.
  bool ended = false;
  for (const auto& f : std::filesystem::recursive_directory_iterator(c.p / ".karkas")) {
    if (f.path().extension() != ".jsonl" || !contains(f.path().string(), "runs")) continue;
    const auto text = test::read(f.path());
    if (contains(text, "is it empty?")) ended = contains(text, "\"cancelled\"");
  }
  CHECK_MESSAGE(ended, r.err);
}
#endif
