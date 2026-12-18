#include <doctest/doctest.h>

#include <nlohmann/json.hpp>

#include "kk/core/text.hpp"
#include "kk/metrics/chat.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using json = nlohmann::json;

namespace {

std::string user(const json& content) { return json{{"type", "user"}, {"message", {{"role", "user"}, {"content", content}}}}.dump() + "\n"; }
std::string step(const std::string& id, int read, int written, int output, bool side = false) {
  return json{{"type", "assistant"},
              {"isSidechain", side},
              {"message",
               {{"id", id},
                {"model", "claude-sonnet-5-5"},
                {"usage",
                 {{"input_tokens", 10},
                  {"cache_read_input_tokens", read},
                  {"cache_creation_input_tokens", written},
                  {"cache_creation", {{"ephemeral_1h_input_tokens", written}, {"ephemeral_5m_input_tokens", 0}}},
                  {"output_tokens", output}}}}}}
             .dump() +
         "\n";
}
const json kToolResult = json::array({{{"type", "tool_result"}, {"content", "ok"}}});

core::Config cfg_of() {
  core::Config c;
  c.prices["claude-sonnet-5-5"] = {3.0, 15.0, -1, -1, -1};
  return c;
}

}  // namespace

TEST_CASE("chat: the steps of a session, each once, without the subagents") {
  test::TempDir d{"chat"};
  // A step with two blocks of content is two lines with one id; the last one has the final numbers.
  test::write(d / "s.jsonl", "{\"type\":\"mode\"}\nnot json\n" + user("hello") + step("m1", 0, 30000, 5) + step("m1", 0, 30000, 100) + user(kToolResult) +
                                 step("side", 900000, 0, 1, true) + step("m2", 30000, 5000, 200) + user("more") + step("m3", 35000, 1000, 300));
  auto u = metrics::chat_usage(d / "s.jsonl");
  REQUIRE(u);
  CHECK(u->steps == 3);
  CHECK(u->model == "claude-sonnet-5-5");
  CHECK(u->tokens.output == 600);
  CHECK(u->tokens.cache_read == 65000);
  CHECK(u->tokens.cache_write_1h == 36000);
  CHECK(u->tokens.input == 30);
  CHECK(u->first == 30010);
  CHECK(u->size == 36010);
  CHECK(u->size_before == 35010);  // at "more": a result of a tool is no message of the user
  CHECK(u->mean() == (30010 + 35010 + 36010) / 3);
  CHECK_FALSE(metrics::chat_usage(d / "none.jsonl"));
  const auto line = metrics::chat_line(cfg_of(), *u);
  CHECK_MESSAGE(core::contains(line, "3 steps, 34K tokens a step, now 36K"), line);
  CHECK_MESSAGE(core::contains(line, "$0.24"), line);
  CHECK_FALSE(core::contains(metrics::chat_line(core::Config{}, *u), "$"));
}

TEST_CASE("chat: the chats of a project are found by its path, the newest first") {
  test::TempDir d{"chats"};
  const auto dir = metrics::chats_dir("/home/me/my_site.v2", d.path());
  CHECK(dir == d / "projects/-home-me-my-site-v2");
  test::write(dir / "old.jsonl", user("a") + step("m1", 0, 10000, 1));
  test::write(dir / "new.jsonl", user("a") + step("m1", 0, 20000, 1));
  test::write(dir / "empty.jsonl", "{\"type\":\"mode\"}\n");  // no step: no chat
  std::filesystem::last_write_time(dir / "old.jsonl", std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
  auto all = metrics::project_chats("/home/me/my_site.v2", d.path());
  REQUIRE(all.size() == 2);
  CHECK(all[0].file.filename() == "new.jsonl");
  CHECK(all[1].size == 10010);
  CHECK(metrics::project_chats("/home/me/my_site.v2", d.path(), 1).size() == 1);
  CHECK(metrics::project_chats("/nowhere", d.path()).empty());
}

TEST_CASE("chat: a new chat is proposed when the limit is passed and at each half of it after, not at every answer") {
  auto cfg = cfg_of();
  auto hint = [&](std::int64_t before, std::int64_t now) {
    metrics::ChatUsage u;
    u.steps = 12;
    u.first = 28000;
    u.size_before = before;
    u.size = now;
    return metrics::chat_hint(cfg, u);
  };
  CHECK(hint(60000, 99000).empty());
  const auto h = hint(90000, 101000);
  CHECK_MESSAGE(core::contains(h, "101K"), h);
  CHECK(core::contains(h, "/clear"));
  CHECK(core::contains(h, "28K"));
  CHECK(hint(101000, 149000).empty());
  CHECK_FALSE(hint(101000, 151000).empty());
  CHECK(hint(200000, 90000).empty());  // compacted
  cfg.chat_tokens = 0;
  CHECK(hint(90000, 300000).empty());
}

TEST_CASE("chat: a big code file of the project is read in pieces, everything else as it is") {
  test::FixtureCopy p{"wavkit"};
  core::Config cfg;
  cfg.read_bytes = 1000;
  const auto big = p / "blocks/stream/ring/impl/big.cpp";
  test::write(big, std::string(400, 'a') + "\n" + std::string(700, 'b') + "\n");
  const auto h = metrics::read_hint(cfg, p.path(), big, false);
  CHECK_MESSAGE(core::contains(h, "kk_code(block=\"stream.ring\""), h);
  CHECK(core::contains(h, "offset"));
  CHECK(metrics::read_hint(cfg, p.path(), big, true).empty());  // a part
  test::write(p / "blocks/stream/ring/impl/small.cpp", "int a;\n");
  CHECK(metrics::read_hint(cfg, p.path(), p / "blocks/stream/ring/impl/small.cpp", false).empty());
  test::write(p / "notes.md", std::string(5000, 'x'));
  CHECK(metrics::read_hint(cfg, p.path(), p / "notes.md", false).empty());
  test::TempDir out{"outside"};
  test::write(out / "big.cpp", std::string(5000, 'x'));
  CHECK(metrics::read_hint(cfg, p.path(), out / "big.cpp", false).empty());
  cfg.read_bytes = 0;
  CHECK(metrics::read_hint(cfg, p.path(), big, false).empty());
}
