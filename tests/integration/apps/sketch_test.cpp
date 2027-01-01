// karkas task --sketch (docs/adr/0035, 0099): what the human drew on a level that has blocks goes to the orchestrator. The program itself
// runs, a server on this machine stands in for the AI.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <string>

#include "kk/agents/prototype.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/test/ai_server.hpp"
#include "kk/test/own_agents.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using base::contains;

#ifndef _WIN32
namespace {

struct Project {
  const test::OwnAgents on;  // a sketch goes out to them as a task (docs/adr/0128)
  Project() { test::write(p / "karkas.toml", ai.config()); }
  // karkas <args> in the project: all it says.
  [[nodiscard]] std::string karkas(const std::string& args) const {
    base::RunOptions o;
    o.argv = base::shell_argv(std::string("exec '") + KK_KARKAS + "' " + args + " 2>&1");
    o.cwd = p.path();
    test::OwnAgents::hand_on(o.env);
    o.timeout = std::chrono::seconds(100);
    const auto r = base::run(o);
    REQUIRE(r);
    return r->output;
  }
  [[nodiscard]] agents::Sketch sketch() const { return agents::load_sketch(p.path()).value(); }

  test::FixtureCopy p{"wavkit"};
  test::AiServer ai;  // it has nothing to say: a run ends at its first question, its ticket stays
};

}  // namespace

TEST_CASE("sketch: what was drawn between the blocks of a level goes out as a task and counts as given from then on (ADR 0099)") {
  Project c;
  CHECK(contains(c.karkas("task --sketch"), "no prototype"));

  agents::Sketch s;
  s.scope = "stream";
  s.blocks = {{"meter", "loudness of the stream", "leaf", 0, 0}};
  s.links = {{"app", "stream.meter"}};
  REQUIRE(agents::save_sketch(c.p.path(), s));
  const auto said = c.karkas("task --sketch");
  CHECK_MESSAGE(contains(said, "created T-0001"), said);
  const auto ticket = test::read(c.p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(contains(ticket, "stream.meter (loudness of the stream)"), ticket);
  CHECK_MESSAGE(contains(ticket, "scope   stream, app\n"), ticket);  // the block outside that uses it may change too
  CHECK(c.sketch().sent == "task");
  CHECK(c.sketch().sent_at > 0);

  // Of what was given only the rest goes out again, and there has to be a rest.
  s = c.sketch();
  s.scope = "";
  s.blocks = {{"mix", "", "", 0, 0}};
  s.links.clear();
  REQUIRE(agents::save_sketch(c.p.path(), s));
  CHECK(contains(c.karkas("task --sketch"), "everything of the prototype is in the schema"));
  CHECK_FALSE(std::filesystem::exists(c.p / ".karkas/tickets/T-0002.ksl"));
}

TEST_CASE("sketch: an empty level is not a task, the command that builds it is named (ADR 0099)") {
  Project c;
  test::write(c.p / "blocks/fx/block.ksl", "@block fx\npurpose effects\nkind    group\nthread  any\n");
  agents::Sketch s;
  s.scope = "fx";
  s.blocks = {{"reverb", "", "", 0, 0}};
  REQUIRE(agents::save_sketch(c.p.path(), s));
  const auto said = c.karkas("task --sketch");
  CHECK_MESSAGE(contains(said, "karkas expand fx --sketch"), said);
  CHECK(c.sketch().sent.empty());
}
#endif
