// The folders of a block are named to every agent as this project calls them (T-0019, docs/adr/0100). The worker of a project with src/ for
// impl/ was shown impl/terminal.cpp, and its edit of that file was refused: a turn lost in every session.
#include <doctest/doctest.h>

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

#include "kk/agents/engine.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/build/runner.hpp"
#include "kk/build/testing.hpp"
#include "kk/project/config.hpp"
#include "kk/test/own_folders.hpp"
#include "kk/test/project_setup.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

namespace {

// Everything a model was given with a call: its prompt, the task, the context, the answers until then and the tools.
std::string given(Setup& g, std::size_t call) {
  std::string out = g.sent(call);
  for (const auto& t : g.model.calls.at(call).req.tools) out += "\n" + t.name + ": " + t.description + " " + t.input_schema_json;
  return out;
}

void none_says_a_usual_name(Setup& g) {
  for (std::size_t i = 0; i < g.model.calls.size(); ++i) {
    const auto wrong = usual_folders(given(g, i));
    CHECK_MESSAGE(wrong.empty(), "call " << i << " of " << g.model.calls.size() << ":\n" << wrong);
  }
}

// A ring of frames and the player that reads it, in folders of their own names.
struct Own : Setup {
  explicit Own(bool written = true) {
    write(d / "project.ksl", std::string("@project sound\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\nidea    plays sound\n") + kOwnFolders);
    write(d / "src/ring/block.ksl",
          "@block ring\npurpose keeps frames\nkind leaf\nthread any\nfn next(at: int) -> int\ninv after the last place comes the first\n");
    write(d / "src/player/block.ksl", "@block player\npurpose plays them\nkind entry\nthread main\ncall ring:next\n");
    write(d / "src/ring/include/ring.hpp", "#pragma once\nnamespace ring {\nint next(int at);\n}\n");
    if (!written) return;
    write(d / "src/ring/code/ring.cpp", "#include \"ring.hpp\"\nint ring::next(int at) {\n  return (at + 1) % 7;\n}\n");
    write(d / "src/player/code/main.cpp", "#include \"ring.hpp\"\nint main() { return ring::next(6); }\n");
  }
  void repairs() {
    model.tool("write_file", {{"path", "code/ring.cpp"}, {"content", "#include \"ring.hpp\"\nint ring::next(int at) {\n  return (at + 1) % 8;\n}\n"}});
    model.tool("report", {{"status", "fixed"}, {"cause", "one place too few"}, {"fix", "eight places"}});
  }
};

}  // namespace

TEST_CASE("own folders: the worker of a bug and who tries its repair read the names of the project's folders (T-0019, ADR 0100)") {
  Own g;
  g.model.tool("dispatch", dispatch("ring"));
  g.repairs();
  const std::string attack = "src/ring/checks/unit/attack.cpp";
  g.model.tool("write_file", {{"path", attack}, {"content", "TEST_CASE(\"turns\") {}\n"}});
  g.model.tool("report", {{"status", "done"}, {"fix", "every ring up to 9 places"}});
  const auto r = g.start().debug("the ring leaves a frame out", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 5);
  const auto worker = given(g, 1);
  for (const char* named : {"--- code\n", "code/ring.cpp", "include/ring.hpp", "checks/unit/"}) CHECK_MESSAGE(base::contains(worker, named), worker);
  CHECK_MESSAGE(base::contains(given(g, 3), "src/ring/checks/unit/"), given(g, 3));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
  none_says_a_usual_name(g);
}

TEST_CASE("own folders: whoever designs, writes the tests, the code and the program reads them too (T-0019, ADR 0100)") {
  Own g(false);
  auto& engine = g.start();
  g.model.tool("write_api", {{"block", "ring"}, {"file", "ring.hpp"}, {"code", "#pragma once\nnamespace ring {\nint next(int at);\n}\n"}});
  g.model.tool("report", {{"status", "done"}, {"summary", "the header"}});
  const auto x = engine.expand("ring", false);
  REQUIRE_MESSAGE(x, (x ? "" : x.error().str()));
  const auto a = engine.approve("api");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  g.model.tool("write_file", {{"path", "checks/contract/ring_test.cpp"}, {"content", "TEST_CASE(\"after the last place comes the first\") {}\n"}});
  g.model.tool("report", {{"status", "done"}, {"fix", "one test"}});
  g.repairs();
  g.model.tool("write_file", {{"path", "code/compose.cpp"}, {"content", "#include \"ring.hpp\"\nint run_app(int, char**) { return ring::next(6); }\n"}});
  g.model.tool("report", {{"status", "done"}, {"fix", "the program"}});
  const auto i = engine.implement("all");
  REQUIRE_MESSAGE(i, (i ? "" : i.error().str()));
  REQUIRE(g.model.calls.size() == 8);
  CHECK_MESSAGE(base::contains(g.sent(0), "You are the ARCHITECT"), g.sent(0));
  CHECK_MESSAGE(base::contains(g.sent(2), "You are the TESTER"), g.sent(2));
  CHECK_MESSAGE(base::contains(g.sent(4), "You are the WORKER"), g.sent(4));
  CHECK_MESSAGE(base::contains(g.sent(6), "composition root"), g.sent(6));
  none_says_a_usual_name(g);
}

TEST_CASE("own folders: a change approved on the way and the repair of the whole project say them (T-0019, ADR 0100)") {
  Own g;
  g.cfg.auto_approve = true;
  build::TestRun broken;
  broken.broken = {"player"};
  broken.errors = {"src/player/code/main.cpp:2:21: error: 'last' is not a member of 'ring'"};
  broken.build_summary = broken.errors.front();
  broken.text = "build failed\n" + broken.build_summary + "\n";
  g.tests.check_fn = states({whole(), broken, whole()});
  g.model.tool("dispatch", dispatch("ring"));
  g.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "the player asks for the last place"}, {"proposal", "~ @block ring\n+ fn last() -> int\n"}});
  g.model.tool("write_file", {{"path", "code/ring.cpp"}, {"content", "#include \"ring.hpp\"\nint ring::next(int at) { return (at + 1) % 8; }\nint ring::last() { return 7; }\n"}});
  g.model.tool("report", {{"status", "done"}, {"cause", ""}, {"fix", "last()"}, {"api", "changed"}});
  g.model.tool("close", {{"verdict", "done"}});
  g.model.tool("write_file", {{"path", "src/player/code/main.cpp"}, {"content", "#include \"ring.hpp\"\nint main() { return ring::last(); }\n"}});
  g.model.tool("report", {{"status", "done"}, {"fix", "the player asks the ring"}});
  const auto r = g.start().task("the player knows the last place");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 7, g.ticket());
  CHECK_MESSAGE(base::contains(g.ticket(), "ring: declared `int last();` in include/ring.hpp"), g.ticket());
  CHECK_MESSAGE(base::contains(g.sent(5), "You are the REPAIR agent"), g.sent(5));
  none_says_a_usual_name(g);
}

TEST_CASE("own folders: a contract test that is wrong and the tests of a new guarantee are named with them (T-0019, ADR 0100)") {
  Own g;
  g.model.tool("dispatch", dispatch("ring"));
  g.model.tool("report", {{"status", "needs_tester"}, {"cause", "the contract test counts eight places"}, {"fix", "count seven"}});
  g.model.tool("report", {{"status", "done"}, {"fix", "it counts seven"}});
  const auto r = g.start().debug("the contract test of the ring fails", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 3);
  CHECK_MESSAGE(base::contains(g.sent(2), "in a contract test (checks/contract)"), g.sent(2));
  CHECK_MESSAGE(base::contains(g.ticket(), "checks/contract (tester)"), g.ticket());
  none_says_a_usual_name(g);

  Own f;
  f.cfg.auto_approve = true;
  f.tests.fn = [&f](const std::vector<std::string>&) {
    auto run = whole();
    if (f.model.calls.size() != 4) return run;  // the tests the tester has just written
    run.ok = false;
    build::BlockTests ring;
    ring.block = "ring";
    ring.failures = {"contract: after a reset the ring is empty"};
    run.blocks = {ring};
    run.text = "fail ring contract: after a reset the ring is empty\n";
    return run;
  };
  f.model.tool("propose_change", {{"reason", "the ring can be reset"}, {"diff", "~ @block ring\n+ fn reset() -> void\n+ inv after a reset the ring is empty"}});
  f.model.tool("dispatch", dispatch("ring"));
  f.model.tool("report", {{"status", "done"}, {"fix", "reset() is there"}});
  f.model.tool("report", {{"status", "done"}, {"fix", "a test of the reset"}});
  f.model.tool("report", {{"status", "done"}, {"fix", "the reset empties it"}});
  f.model.tool("close", {{"verdict", "done"}});
  const auto t = f.start().task("the ring can be reset");
  REQUIRE_MESSAGE(t, (t ? "" : t.error().str()));
  REQUIRE_MESSAGE(f.model.calls.size() == 6, f.ticket());
  CHECK_MESSAGE(base::contains(f.sent(4), "without touching checks/contract"), f.sent(4));
  none_says_a_usual_name(f);
}

TEST_CASE("own folders: what stops a ticket names them to the human (T-0019, ADR 0100)") {
  Own g;
  g.model.tool("dispatch", dispatch("ring"));
  g.model.tool("report", {{"status", "needs_contract_change"}, {"cause", "the player needs the last place"}, {"fix", "the human decides"}});
  g.model.tool("escalate", {{"note", "a new function of the ring"}});
  const auto r = g.start().debug("the last place is unknown", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto again = g.engine->run_ticket("T-0001");
  REQUIRE_FALSE(again);
  CHECK_MESSAGE(base::contains(again.error().message, "nothing changed since (cards, include/, approvals, the AI)"), again.error().message);
  none_says_a_usual_name(g);
}

TEST_CASE("own folders: a folder called what another one is usually called is named right (T-0019, ADR 0100)") {
  Own g;
  const auto dirs = read(g.d / "project.ksl");
  write(g.d / "project.ksl", base::replace_all(dirs, "api=include", "api=impl"));  // the headers lie in impl/, the code in code/
  std::filesystem::rename(g.d / "src/ring/include", g.d / "src/ring/impl");
  write(g.d / "src/clock/block.ksl", "@block clock\npurpose tells the time\nkind leaf\nthread any\nfn now() -> int\n");
  write(g.d / "src/clock/impl/clock.hpp", "#pragma once\nnamespace clock_ {\nint now();\n}\n");
  write(g.d / "src/clock/code/clock.cpp", "#include \"clock.hpp\"\nint clock_::now() { return 1; }\n");
  auto& engine = g.start();
  const auto a = engine.approve("api", "clock");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  write(g.d / "src/ring/impl/ring.hpp", "#pragma once\nnamespace ring {\nint next(int at, int step);\n}\n");
  g.model.tool("dispatch", dispatch("ring"));
  g.repairs();
  const auto r = engine.debug("the ring turns too early", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() >= 2);
  CHECK_MESSAGE(base::contains(g.sent(1), "unfrozen; impl/ and the card differ: fn next takes 1 parameter(s) in the card but 2 in impl/."), g.sent(1));
  CHECK_MESSAGE(base::contains(given(g, 1), "e.g. code/ring.cpp"), given(g, 1));
}
