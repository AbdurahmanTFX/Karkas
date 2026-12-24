// karkas adapt (docs/adr/0061): the architect makes an imported group meaningful with a scripted model.
#include <doctest/doctest.h>

#include <filesystem>

#include "kk/agents/engine.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;
using json = nlohmann::json;

namespace {

struct Rig {
  test::FixtureCopy p{"wavkit"};
  test::ScriptedModel model;
  test::FakeTests tests;
  std::unique_ptr<agents::Engine> engine;
  Rig() {
    agents::EngineOptions o;
    o.providers = model.factory();
    o.tests = &tests;
    auto e = agents::Engine::create(p.path(), test::test_config(), o);
    REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
    engine = std::move(*e);
  }
};

}  // namespace

TEST_CASE("adapt: a group's edits and guarantees inside it are kept, the rest is dropped and named") {
  Rig rig;
  rig.model.tool("submit_adaptation", {{"script", "purpose dsp.echo adds a delayed, quieter copy of the signal\n"
                                                  "move app dsp\n"
                                                  "rename dsp.gain volume\n"},
                                       {"guarantees", "inv dsp.echo the delay never exceeds one second\ninv io.reader must not appear\n"},
                                       {"report", "named the echo and the gain"}});
  auto r = rig.engine->adapt("dsp", true, false);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  INFO(*r);
  CHECK(base::contains(*r, "group dsp: 2 edits (2 dropped), guarantees proposed as C-0001"));
  CHECK(base::contains(*r, "dropped: move app dsp"));
  CHECK(base::contains(*r, "dropped: inv io.reader must not appear"));
  REQUIRE(rig.model.calls.size() == 1);
  const auto& req = rig.model.calls[0].req;
  REQUIRE(req.tools.size() == 1);  // direct: nothing but the submit tool
  CHECK(req.tools[0].name == "submit_adaptation");
  auto sent = test::ScriptedModel::request_text(req);
  CHECK(base::contains(sent, "--- the group dsp"));
  CHECK(base::contains(sent, "dsp.echo (leaf) purpose: "));
  CHECK(base::contains(test::read(rig.p / ".karkas/changes/C-0001.ksl"), "the delay never exceeds one second"));
  bool script_written = false;
  for (const auto& f : std::filesystem::directory_iterator(rig.p / ".karkas/adapt")) {
    auto text = test::read(f.path());
    script_written = base::contains(text, "purpose dsp.echo adds a delayed, quieter copy of the signal") &&
                     !base::contains(text, "move app dsp");
  }
  CHECK(script_written);
}

TEST_CASE("adapt: with apply the edit script changes the cards at once") {
  Rig rig;
  rig.model.tool("submit_adaptation", {{"script", "purpose dsp.echo adds a delayed copy of the signal\n"}, {"guarantees", ""}});
  auto r = rig.engine->adapt("dsp", true, true);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  INFO(*r);
  CHECK(base::contains(*r, "applied 1 edits"));
  auto s = project::load_schema(rig.p.path());
  REQUIRE(s);
  REQUIRE(s->find("dsp.echo") != nullptr);
  CHECK(s->find("dsp.echo")->purpose.value == "adds a delayed copy of the signal");
}

TEST_CASE("adapt: only groups can be adapted, and the estimate names every group top down") {
  Rig rig;
  CHECK_FALSE(rig.engine->adapt("dsp.echo", true, false));
  auto est = rig.engine->adapt_estimate("all", true);
  REQUIRE(est);
  CHECK(base::contains(*est, "5 groups"));
  CHECK(est->find("(top level)") < est->find("dsp"));
}
