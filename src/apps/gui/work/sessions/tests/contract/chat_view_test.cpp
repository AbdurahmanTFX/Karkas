// What the chat shows of a conversation (docs/adr/0071).
#include <doctest/doctest.h>

#include <string>

#include "kk/gui/chat_view.hpp"

using namespace kk::gui;
using Kind = ChatEntry::Kind;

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
  CHECK(t[1].steps == std::vector<std::size_t>{2, 3});
  CHECK(t[1].answers == std::vector<std::size_t>{4});
  CHECK(t[2].steps == std::vector<std::size_t>{7});
  CHECK(t[2].answers == std::vector<std::size_t>{6});
  CHECK(chat_turns({}).empty());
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
