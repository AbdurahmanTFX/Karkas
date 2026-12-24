#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <string>

#include "kk/agents/answer_tools.hpp"
#include "kk/base/text.hpp"

using namespace kk;
using nlohmann::json;

namespace {

agents::Tool verdict() { return {"verdict", "Say what it is.", R"({"type": "object", "properties": {"is": {"type": "string"}}})"}; }
std::string only_good(const json& j) { return j.value("is", "") == "good" ? "" : "- is must be good, not '" + j.value("is", "") + "'"; }

}  // namespace

TEST_CASE("answer tools: a wrong answer comes back with what is wrong, a right one ends the run") {
  agents::AnswerToolHost h(verdict(), only_good);
  REQUIRE(h.tools().size() == 1);
  CHECK(h.tools()[0].name == "verdict");
  const auto wrong = h.call({"1", "verdict", R"({"is": "bad"})"});
  CHECK(wrong.is_error);
  CHECK_FALSE(wrong.terminal);
  CHECK(base::contains(wrong.content, "is must be good, not 'bad'"));
  CHECK(base::contains(wrong.content, "whole answer again"));
  CHECK_FALSE(h.taken());
  const auto right = h.call({"2", "verdict", R"({"is": "good"})"});
  CHECK(right.terminal);
  CHECK_FALSE(right.is_error);
  CHECK(h.taken());
  CHECK(h.answers() == 2);
  CHECK(h.problem().empty());
}

TEST_CASE("answer tools: after the repeats the run ends without an answer") {
  agents::AnswerToolHost h(verdict(), only_good, 1);
  CHECK_FALSE(h.call({"1", "verdict", "no json"}).terminal);
  const auto last = h.call({"2", "verdict", R"({"is": "worse"})"});
  CHECK(last.terminal);
  CHECK(last.is_error);
  CHECK_FALSE(h.taken());
  CHECK(base::contains(h.problem(), "worse"));
}

TEST_CASE("answer tools: nothing else can be called, and that costs no repeat") {
  agents::AnswerToolHost h(verdict(), only_good, 0);
  const auto other = h.call({"1", "read_file", R"({"path": "a"})"});
  CHECK(other.is_error);
  CHECK_FALSE(other.terminal);
  CHECK(base::contains(other.content, "verdict"));
  CHECK(h.call({"2", "verdict", R"({"is": "good"})"}).terminal);
  CHECK(h.taken());
}
