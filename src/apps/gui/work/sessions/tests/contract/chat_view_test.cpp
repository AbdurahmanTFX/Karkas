// What the chat shows of a conversation (docs/adr/0071).
#include <doctest/doctest.h>

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/gui/chat_view.hpp"

using namespace kk::gui;
using Kind = ChatEntry::Kind;
using Places = std::vector<std::size_t>;
using Strings = std::vector<std::string>;

TEST_CASE("chat view: a message, its steps and its answer are one turn") {
  std::vector<ChatEntry> e(8);
  e[0].kind = Kind::Info;
  e[1].kind = Kind::User;
  e[2].kind = Kind::Progress;
  e[3].kind = Kind::Log;
  e[4].kind = Kind::Result;
  e[5].kind = Kind::User;
  e[6].kind = Kind::Error;
  e[7].kind = Kind::Progress;
  auto t = chat_turns(e);
  REQUIRE(t.size() == 3);
  CHECK(t[0].user == ChatTurn::kNone);
  CHECK(t[0].answers == std::vector<std::size_t>{0});
  CHECK(t[1].user == 1);
  REQUIRE(t[1].parts.size() == 1);
  CHECK(t[1].parts[0].steps == Places{2, 3});
  CHECK(t[1].parts[0].said == ChatTurn::kNone);
  CHECK(t[1].answers == Places{4});
  REQUIRE(t[2].parts.size() == 1);
  CHECK(t[2].parts[0].steps == Places{7});
  CHECK(t[2].answers == Places{6});
  CHECK(chat_turns({}).empty());
}

TEST_CASE("chat view: what the assistant says between its steps stands where it was said (ADR 0098)") {
  const auto t = chat_turns({{Kind::User, "do it"}, {Kind::Said, "I look first."}, {Kind::Progress, "kk_view a"}, {Kind::Log, "x"}, {Kind::Said, "Now the agents."}, {Kind::Progress, "created T-0001"}, {Kind::Result, "Done."}, {Kind::Progress, "late"}});
  REQUIRE(t.size() == 1);
  REQUIRE(t[0].parts.size() == 3);
  CHECK(t[0].parts[0].steps.empty());
  CHECK(t[0].parts[0].said == 1);
  CHECK(t[0].parts[1].steps == Places{2, 3});
  CHECK(t[0].parts[1].said == 4);
  CHECK(t[0].parts[2].steps == Places{5, 7});
  CHECK(t[0].parts[2].said == ChatTurn::kNone);
  CHECK(t[0].answers == Places{6});
}

TEST_CASE("chat view: which AI answered and what it took is no step, it stands with the answer (ADR 0098)") {
  const std::vector<ChatEntry> e = {{Kind::User, "hello"}, {Kind::Progress, "deepseek-chat · 1 step · $0.0004"}, {Kind::Result, "Hello!"},
                                    {Kind::User, "do it"}, {Kind::Said, "I start."}, {Kind::Progress, "created T-0001"}, {Kind::Progress, "a/b · 12 steps · $0.0000"}, {Kind::Result, "Done."},
                                    {Kind::User, "again"}, {Kind::Progress, "worker core · 3 steps to go"}};
  const auto t = chat_turns(e);
  REQUIRE(t.size() == 3);
  CHECK(t[0].parts.empty());
  CHECK(left_by(e, t[0]).spent == "deepseek-chat · $0.0004");
  REQUIRE(t[1].parts.size() == 2);
  CHECK(t[1].parts[1].steps == Places{5});
  CHECK(left_by(e, t[1]).spent == "a/b");  // no price is known, or it is free
  REQUIRE(t[2].parts.size() == 1);
  CHECK(t[2].parts[0].steps == Places{9});
  CHECK(left_by(e, t[2]).spent.empty());
}

TEST_CASE("chat view: what the assistant leaves for the human is read from its steps, not from its words (ADR 0098)") {
  const std::vector<ChatEntry> e = {{Kind::User, "go on"},
                                    {Kind::Progress, "created T-0003"},
                                    {Kind::Progress, "T-0003: scoped to dsp"},
                                    {Kind::Progress, "T-0001: the work goes on"},
                                    {Kind::Progress, "approves C-0002 on the words \"yes\""},
                                    {Kind::Progress, "C-0005 needs human approval (karkas approve C-0005)"},
                                    {Kind::Progress, "next: karkas approve L0"},
                                    {Kind::Progress, "next: karkas approve L0, karkas implement <block>"},
                                    {Kind::Result, "T-0009 and C-0001 are old. next: karkas expand --all"},
                                    {Kind::User, "hello"},
                                    {Kind::Result, "Hello!"},
                                    {Kind::User, "a note about the office"},
                                    {Kind::Progress, "proposal N-0001: 1 edit (+ office)"},
                                    {Kind::Result, "N-0007 is another one."}};
  const auto t = chat_turns(e);
  REQUIRE(t.size() == 3);
  const auto left = left_by(e, t[0]);
  CHECK(left.tickets == Strings{"T-0003", "T-0001"});
  CHECK(left.changes == Strings{"C-0005"});
  CHECK(left.next == Strings{"/approve L0"});
  const auto none = left_by(e, t[1]);
  CHECK(none.tickets.empty());
  CHECK(none.changes.empty());
  CHECK(none.next.empty());
  CHECK(none.proposals.empty());
  CHECK(left_by(e, t[2]).proposals == Strings{"N-0001"});  // of the notes assistant
}

TEST_CASE("chat view: a link of an answer to a file of the project, with its line (ADR 0098)") {
  const std::filesystem::path root = "/home/me/proj";
  auto at = [&](const char* href) {
    const auto f = project_file(root, href);
    return f ? f->first + ":" + std::to_string(f->second) : std::string("no");
  };
  CHECK(at("src/a.cpp") == "src/a.cpp:0");
  CHECK(at("src/a.cpp:12") == "src/a.cpp:12");
  CHECK(at("./src/a.cpp#L7") == "src/a.cpp:7");
  CHECK(at("src/a.cpp:12:3") == "src/a.cpp:12");
  CHECK(at("src/my%20file.cpp#L7-L9") == "src/my file.cpp:7");
  CHECK(at("/home/me/proj/docs/x.md") == "docs/x.md:0");
  CHECK(at("/etc/passwd") == "no");
  CHECK(at("../other/a.cpp") == "no");
  CHECK(at("src/../../a.cpp") == "no");
  CHECK(at("https://example.com/a.cpp") == "no");
  CHECK(at("") == "no");
  CHECK(at("#part") == "no");
}

TEST_CASE("chat view: the state and the result of a ticket are read from its KSL") {
  auto a = read_answer(
      "@ticket T-0007 kind=feature\nkind feature\nstatus closed\ntask \"add a volume knob\"\nfact core.gain is linear\n--- trail\n"
      "root -> audio  note\n--- result\nstatus done\nfix added Gain::set_volume\nfiles audio/src/gain.cpp\n"
      "cost in=10 out=20 cache_write=0 cache_read=0 usd=0.1234\n");
  CHECK(a.ticket == "T-0007");
  CHECK(a.status == "closed");
  CHECK(a.cost == "$0.12");
  REQUIRE(a.lines.size() == 2);
  CHECK(a.lines[0] == std::pair<std::string, std::string>{"fix", "added Gain::set_volume"});
  CHECK(a.lines[1].first == "files");
  // The short form a stopped run prints: its note is what to read.
  a = read_answer("@ticket T-0008 kind=bug\nstatus  escalated\nnote C-0001 needs human approval\n");
  CHECK(a.status == "escalated");
  REQUIRE(a.lines.size() == 1);
  CHECK(a.lines[0].second == "C-0001 needs human approval");
  CHECK(a.cost.empty());
  // Not a ticket: shown as it is.
  CHECK(read_answer("all 12 tests passed\n").ticket.empty());
  CHECK(read_answer("").ticket.empty());
}

TEST_CASE("chat view: the next steps a text names become commands of the chat") {
  CHECK(next_commands("STOP: review the top level, edit the cards if needed, then: karkas approve L0\n") == std::vector<std::string>{"/approve L0"});
  CHECK(next_commands("L0 approved. next: karkas expand --all\n") == std::vector<std::string>{"/expand --all"});
  CHECK(next_commands("next: karkas expand core.parser  (the architect)\nthen: karkas approve api, karkas implement <block>\n") ==
        std::vector<std::string>{"/expand core.parser", "/approve api"});
  CHECK(next_commands("continue with: karkas ticket run T-0012") == std::vector<std::string>{"/ticket run T-0012"});
  CHECK(next_commands("T-0012 is closed (karkas ticket run T-0012 --force reopens it)").empty());
  CHECK(next_commands("C-0003 needs human approval (karkas approve C-0003)").empty());  // it has its own card
}
