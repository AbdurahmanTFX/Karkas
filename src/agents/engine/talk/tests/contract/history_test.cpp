#include <doctest/doctest.h>

#include <cstddef>
#include <string>
#include <vector>

#include "kk/agents/talk.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/text.hpp"
#include "kk/project/conversation.hpp"

using namespace kk;
using Line = project::ConversationLine;
using Kind = Line::Kind;

namespace {

Line human(const std::string& text, const std::string& mode = "talk") { return {.kind = Kind::User, .text = text, .mode = mode}; }
Line answer(const std::string& text) { return {.kind = Kind::Result, .text = text, .mode = "talk"}; }

std::size_t weight(const std::vector<agents::Said>& all) {
  std::size_t n = 0;
  for (const auto& s : all) n += s.text.size();
  return n;
}

}  // namespace

TEST_CASE("history: what was said is said by its sides, in order (ADR 0098)") {
  const auto h = agents::history_of({human("hello"), {.kind = Kind::Progress, .text = "cost $0.01"}, {.kind = Kind::Log, .text = "a log line"},
                                     {.kind = Kind::Said, .text = "Let me look."}, answer("Hi. The game has a player.")},
                                    24000);
  CHECK(h == std::vector<agents::Said>{{true, "hello"}, {false, "Let me look."}, {false, "Hi. The game has a player."}});
}

TEST_CASE("history: what the program did is a note on the human's side, not words of the assistant (ADR 0098)") {
  const auto h = agents::history_of({human("add a jump", "task"),  // a window from before the assistant
                                     {.kind = Kind::Progress, .text = "created T-0012", .ticket = "T-0012"},
                                     {.kind = Kind::Result, .text = "T-0012: closed\n" + std::string(9000, 'x') + "\ncost $0.10"},
                                     human("/check", "command"),
                                     {.kind = Kind::Error, .text = "no such block"},
                                     {.kind = Kind::Info, .text = "killed"}},
                                    24000);
  REQUIRE(h.size() == 6);
  for (const auto& s : h) CHECK(s.human);
  CHECK(h[0].text == "(given to the agents, not to you) add a jump");
  CHECK(h[1].text == "[Karkas: created T-0012]");
  CHECK(h[2].text.starts_with("[Karkas: "));
  CHECK(base::contains(h[2].text, "T-0012: closed"));
  CHECK(base::contains(h[2].text, "cost $0.10"));  // the end of a long result says how it ended
  CHECK(h[2].text.size() < 3000);
  CHECK(h[3].text == "/check");
  CHECK(h[4].text == "[Karkas: error: no such block]");
  CHECK(h[5].text == "[Karkas: killed]");
}

TEST_CASE("history: a message about a block or a ticket says so (ADR 0098)") {
  Line m = human("what does it do?");
  m.scope = "block game.player";
  const auto h = agents::history_of({m}, 24000);
  REQUIRE(h.size() == 1);
  CHECK(base::contains(h[0].text, "block game.player"));
  CHECK(h[0].text.ends_with("what does it do?"));
}

TEST_CASE("history: of a long conversation the end goes along, and its beginning stays where it is (ADR 0098)") {
  constexpr std::size_t kChapter = 1000;
  std::vector<Line> lines;
  std::string first;
  int moved = 0;
  for (int i = 0; i < 200; ++i) {
    lines.push_back(human("question " + std::to_string(i)));
    lines.push_back(answer("answer " + std::to_string(i) + " " + std::string(80, '.')));
    const auto h = agents::history_of(lines, kChapter);
    REQUIRE_FALSE(h.empty());
    CHECK(h.front().human);
    CHECK(base::contains(h.back().text, "answer " + std::to_string(i) + " "));
    CHECK(weight(h) < 2 * kChapter + 300);
    if (weight(h) < kChapter) CHECK(h.front().text == "question 0");  // a short one goes whole
    if (h.front().text != first) ++moved;
    first = h.front().text;
  }
  CHECK(moved > 5);
  CHECK(moved < 30);  // most messages add to the request and change nothing before it
}

TEST_CASE("history: one message of a megabyte does not fill the request (ADR 0098)") {
  const auto h = agents::history_of({human("start " + std::string(1 << 20, 'a') + " end"), answer("ok")}, 8000);
  REQUIRE(h.size() == 2);
  CHECK(h[0].text.size() < 5000);
  CHECK(h[0].text.starts_with("start "));
  CHECK(h[0].text.ends_with(" end"));
  CHECK(agents::history_of({}, 8000).empty());
  // Cut between letters, not inside one.
  std::string russian;
  for (int i = 0; i < 9000; ++i) russian += "ж";
  const auto cut = agents::history_of({human(russian)}, 1001).front().text;
  CHECK(base::truncate_utf8(cut, cut.size()) == cut);
  CHECK(base::contains(cut, "ж"));
  for (std::size_t i = 0; i < cut.size();) {
    const auto c = static_cast<unsigned char>(cut[i]);
    if (c < 0x80) {
      ++i;
      continue;
    }
    REQUIRE(cut.substr(i, 2) == "ж");
    i += 2;
  }
}
