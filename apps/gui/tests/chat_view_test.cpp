// What the chat shows of a conversation, and the text of its box with lines wrapped (docs/adr/0071).
#include <doctest/doctest.h>

#include <string>

#include "chat_view.hpp"
#include "wrapped_text.hpp"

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

namespace {

// Lines of at most `n` bytes, broken after a space where there is one.
ui::WrappedText::Breaks every(std::size_t n) {
  return [n](std::string_view s) {
    std::vector<std::size_t> out;
    std::size_t from = 0;
    while (true) {
      auto nl = s.find('\n', from);
      auto end = nl == std::string_view::npos ? s.size() : nl;
      if (end - from <= n) {
        if (nl == std::string_view::npos) return out;
        from = nl + 1;
        continue;
      }
      auto sp = s.rfind(' ', from + n);
      from = sp == std::string_view::npos || sp < from ? from + n : sp + 1;
      out.push_back(from);
    }
  };
}

}  // namespace

TEST_CASE("message box: lines wrap while typing and the text stays without the breaks") {
  ui::WrappedText t;
  auto w = every(10);
  t.set("one two three four", w);
  CHECK(t.text() == "one two three four");
  CHECK(t.shown() == "one two \nthree four");
  CHECK(t.lines() == 2);
  // Typing at the end: the cursor goes on.
  ui::WrappedText::Cursor c{20, 20, 20};
  std::string now = t.shown() + "!";
  c = {now.size(), now.size(), now.size()};
  CHECK(t.update(now, c, w));
  CHECK(t.text() == "one two three four!");
  CHECK(t.shown() == "one two \nthree \nfour!");
  CHECK(c.at == t.shown().size());
  // Letters in the first line: they still fit, then they push its last word on.
  now = "one X two \nthree \nfour!";
  c = {6, 6, 6};
  CHECK_FALSE(t.update(now, c, w));
  CHECK(t.text() == "one X two three four!");
  now = "one XYZ two \nthree \nfour!";
  c = {8, 8, 8};
  CHECK(t.update(now, c, w));
  CHECK(t.shown() == "one XYZ \ntwo three \nfour!");
  CHECK(c.at == 9);  // before "two", on its line
  now = "one X two \nthree \nfour!";
  t.set("one X two three four!", w);
  // Nothing changed: nothing to put back, the cursor may stand at the end of a wrapped line.
  c = {9, 9, 9};
  now = t.shown();
  CHECK_FALSE(t.update(now, c, w));
  CHECK(c.at == 9);
  // A line break of the user stays.
  t.set("a\nb", w);
  CHECK(t.shown() == "a\nb");
  CHECK(t.part(0, 3) == "a\nb");
  t.set("one two three four", w);
  CHECK(t.part(4, 14) == "two three");  // copied without the break
}

TEST_CASE("message box: Backspace and Delete at a wrapped line take the character next to the break") {
  ui::WrappedText t;
  auto w = every(10);
  const std::string word = "\xD0\xBC\xD0\xB8\xD1\x80";  // three letters of two bytes
  t.set("one two three", w);
  REQUIRE(t.shown() == "one two \nthree");
  // Backspace at the start of "three": the space before it goes.
  ui::WrappedText::Cursor c{9, 9, 9};
  REQUIRE_FALSE(t.update(t.shown(), c, w));
  c = {8, 8, 8};
  CHECK(t.update("one two three", c, w));
  CHECK(t.text() == "one twothree");
  // Delete at the end of the first line: the first letter of the next one goes, all its bytes.
  t.set("one two " + word + word, every(12));
  REQUIRE(t.shown() == "one two \n" + word + word);
  c = {8, 8, 8};
  REQUIRE_FALSE(t.update(t.shown(), c, every(12)));
  (void)t.update("one two " + word + word, c, every(12));
  CHECK(t.text() == "one two " + (word + word).substr(2));
}
