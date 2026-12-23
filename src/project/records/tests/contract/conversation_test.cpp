#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/conversation.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using Line = project::ConversationLine;
using Kind = Line::Kind;

TEST_CASE("conversation: what is added is read back, line by line, in order (ADR 0098)") {
  test::TempDir d{"talk"};
  CHECK(project::load_conversation(d.path()).empty());
  const std::vector<Line> all = {
      {Kind::User, "привет\nвторая строка \"в кавычках\"", "talk", "", 100, "block game, audio", ""},
      {Kind::Said, "Смотрю.", "", "", 101, "", ""},
      {Kind::Progress, "created T-0002", "", "T-0002", 102, "", ""},
      {Kind::Log, "warn", "", "", 103, "", ""},
      {Kind::Result, "Готово.", "", "T-0002", 104, "", ""},
      {Kind::User, "cover it", "task", "", 105, "", "tester"},
      {Kind::Error, "no connection", "", "", 106, "", ""},
      {Kind::Info, "stopped", "", "", 107, "", ""},
  };
  for (const auto& l : all) REQUIRE(project::add_to_conversation(d.path(), l));
  CHECK(project::load_conversation(d.path()) == all);
  CHECK(project::conversation_file(d.path()) == d.path() / ".karkas" / "chat.jsonl");
}

TEST_CASE("conversation: a line without a time gets the time it was written") {
  test::TempDir d{"talk"};
  const auto before = base::unix_now();
  REQUIRE(project::add_to_conversation(d.path(), {.kind = Kind::User, .text = "hi"}));
  const auto lines = project::load_conversation(d.path());
  REQUIRE(lines.size() == 1);
  CHECK(lines[0].ts >= before);
}

TEST_CASE("conversation: the file of an older window is read, broken lines and unknown kinds do no harm") {
  test::TempDir d{"talk"};
  test::write(d / ".karkas/chat.jsonl",
              "{\"kind\":\"user\",\"mode\":\"task\",\"text\":\"привет\",\"ts\":5}\n"
              "\n"
              "{\"kind\":\"user\",\"text\":\n"
              "[1,2]\n"
              "{\"kind\":7,\"text\":[\"no text\"],\"ts\":\"yesterday\"}\n"
              "{\"kind\":\"dance\",\"text\":\"x\",\"ts\":6}\n"
              "{\"kind\":\"result\",\"text\":\"the last one, its line is not ended\",\"ts\":7}");
  const auto lines = project::load_conversation(d.path());
  REQUIRE(lines.size() == 3);
  CHECK(lines[0] == Line{Kind::User, "привет", "task", "", 5, "", ""});
  CHECK(lines[1] == Line{Kind::Info, "x", "", "", 6, "", ""});
  CHECK(lines[2].kind == Kind::Result);
}

TEST_CASE("conversation: a text that is no UTF-8 is kept with its bad bytes replaced") {
  test::TempDir d{"talk"};
  REQUIRE(project::add_to_conversation(d.path(), {.kind = Kind::Log, .text = "caf\xE9 closed", .ts = 1}));
  const auto lines = project::load_conversation(d.path());
  REQUIRE(lines.size() == 1);
  CHECK(lines[0].text == "caf\xEF\xBF\xBD closed");
}

TEST_CASE("conversation: forgetting it leaves the other files of the project") {
  test::TempDir d{"talk"};
  test::write(d / ".karkas/now.ksl", "@now\n");
  REQUIRE(project::add_to_conversation(d.path(), {.kind = Kind::User, .text = "hi"}));
  project::clear_conversation(d.path());
  CHECK(project::load_conversation(d.path()).empty());
  CHECK(std::filesystem::exists(d / ".karkas/now.ksl"));
  project::clear_conversation(d.path());  // there is none any more
}
