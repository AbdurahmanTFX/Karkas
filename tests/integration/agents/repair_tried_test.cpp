// A bug closes after somebody else than the author of its repair tried to break it (docs/adr/0100): the tester comes after the worker, with
// tests, and what it finds goes back to the worker.
#include <doctest/doctest.h>
#include <fmt/format.h>

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/agents/engine.hpp"
#include "kk/agents/router.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/build/runner.hpp"
#include "kk/build/testing.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"
#include "kk/test/project_setup.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using json = nlohmann::json;
using namespace kk::test;

namespace {

build::TestRun fails(const std::string& block, const std::string& what) {
  build::TestRun r;
  r.build_ok = true;
  build::BlockTests t;
  t.block = block;
  t.failures = {what};
  r.blocks = {t};
  r.text = "tests " + block + "\nfail " + what + "\n";
  return r;
}

const std::string kAttack = "blocks/ring/tests/unit/attack.cpp";

// The text of a file, "" when there is none.
std::string there(const std::filesystem::path& p) { return std::filesystem::exists(p) ? test::read(p) : std::string(); }

// A ring of frames and the player that reads it. The bug of the ticket: a place of the ring is left out.
struct Ring : Setup {
  Ring() {
    test::write(d / "project.ksl", "@project sound\nlang    cpp\nbuild   cmake-ninja\nstd     c++20\ntest    doctest\nidea    plays sound\n");
    card("ring", "kind leaf\nthread any\nfn next(at: int) -> int\n");
    card("player", "kind entry\nthread main\ncall ring:next\n");
    test::write(d / "blocks/ring/api/ring.hpp", "#pragma once\nnamespace ring {\nint next(int at);\n}\n");
    test::write(d / "blocks/ring/impl/ring.cpp", "#include \"ring.hpp\"\nint ring::next(int at) {\n  return (at + 1) % 7;\n}\n");
    test::write(d / "blocks/player/impl/main.cpp", "#include \"ring.hpp\"\nint main() { return ring::next(6); }\n");
    tests.fn = [this](const std::vector<std::string>&) { return state(); };
    tests.check_fn = [this] { return state(); };
  }
  // The attack of the tester fails until the code counts by the size of the ring.
  [[nodiscard]] build::TestRun state() const {
    const bool holds = !std::filesystem::exists(d / kAttack) || base::contains(test::read(d / "blocks/ring/impl/ring.cpp"), "size()");
    return holds ? whole() : fails("ring", "unit: turns at every size (" + kAttack + ":3)");
  }
  // The worker writes its repair and reports; `body` is the line of the function.
  void repairs(const std::string& body, const std::string& fix) {
    model.tool("write_file", {{"path", "impl/ring.cpp"}, {"content", "#include \"ring.hpp\"\nint ring::next(int at) {\n  " + body + "\n}\n"}});
    model.tool("report", {{"status", "fixed"}, {"cause", "one place too few"}, {"fix", fix}, {"files", "impl/ring.cpp"}, {"api", "unchanged"}});
  }
  // The tester writes its test and says what came of it.
  void tries(const std::string& status, const std::string& cause, const std::string& fix, const std::string& test = "TEST_CASE(\"turns at every size\") {}\n") {
    model.tool("write_file", {{"path", kAttack}, {"content", test}});
    model.tool("report", {{"status", status}, {"cause", cause}, {"fix", fix}, {"files", {kAttack}}});
  }
  // Said by a session that writes nothing.
  void says(const json& report) { model.tool("report", report); }
  Result<std::string> bug(const std::string& scope = "ring") { return start().debug("the ring leaves a frame out", {}, "human", scope); }
  [[nodiscard]] std::string tier(std::size_t call) const { return model.calls.at(call).tier; }
};

bool tester_of_a_repair(const std::string& asked) { return base::contains(asked, "You are the TESTER of a repair"); }

}  // namespace

TEST_CASE("tried: a bug closes after another agent tried to break its repair and could not (ADR 0100)") {
  Ring g;
  test::write(g.d / "blocks/ring/impl/notes.txt", "sizes: 8\n");
  g.model.tool("write_file", {{"path", "impl/sizes.cpp"}, {"content", "int sizes() { return 8; }\n"}});
  g.repairs("return (at + 1) % ring::size();", "counts by the size of the ring");
  g.tries("done", "", "400 random rings of 1 to 512 places, 90 steps each");
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 5);  // the worker wrote twice and reported, the tester wrote and reported
  const auto asked = g.sent(3);
  REQUIRE_MESSAGE(tester_of_a_repair(asked), asked);
  for (const char* said : {"the ring leaves a frame out",                                      // the bug
                           "one place too few", "counts by the size of the ring",              // the words of the author
                           "-  return (at + 1) % 7;", "+  return (at + 1) % ring::size();",    // the change, line by line
                           "=== blocks/ring/impl/sizes.cpp (ring)", "+int sizes() { return 8; }",
                           "blocks/ring/tests/unit/"}) {
    CHECK_MESSAGE(base::contains(asked, said), said << "\n" << asked);
  }
  CHECK_FALSE_MESSAGE(base::contains(asked, "notes.txt (ring)"), asked);  // it did not change
  CHECK(g.tests.calls.back() == std::vector<std::string>{"ring"});        // the tests of the block after the look, all of them after that
  CHECK(g.tests.checks == 2);
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "400 random rings of 1 to 512 places"), t);
  CHECK_MESSAGE(base::contains(t, kAttack), t);
  CHECK_FALSE(std::filesystem::exists(g.d / ".karkas/cache/before/T-0001.json"));
}

TEST_CASE("tried: who tries the repair writes beside the tests of its author, not over them (ADR 0100)") {
  Ring g;
  const std::string authors = "blocks/ring/tests/unit/ring_test.cpp";
  g.model.tool("write_file", {{"path", "tests/unit/ring_test.cpp"}, {"content", "TEST_CASE(\"seven\") {}\n"}});
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.model.tool("write_file", {{"path", authors}, {"content", "// nothing\n"}});  // refused
  g.tries("done", "", "all sizes");
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 6);
  CHECK_MESSAGE(base::contains(g.sent(4), "in a file of its own"), g.sent(4));
  CHECK(base::contains(test::read(g.d / authors), "seven"));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: what breaks the repair goes back to the worker, a tier higher, and the next repair is tried too (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % 8;", "eight places");
  g.tries("failed", "a ring of 3 places reads place 5", "the 8 in next() is a guess");
  g.model.tool("write_file", {{"path", "tests/unit/attack.cpp"}, {"content", "// nothing\n"}});  // refused: it shows what is still broken
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.says({{"status", "done"}, {"fix", "the same rings again, and growing ones"}});
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 8);
  const auto again = g.sent(4);
  for (const char* said : {"a ring of 3 places reads place 5", "the 8 in next() is a guess", "attack.cpp", "turns at every size", "needs_tester", "every place with the same mistake"}) {
    CHECK_MESSAGE(base::contains(again, said), said << "\n" << again);
  }
  CHECK(g.tier(4) == agents::next_tier(g.tier(0)));
  CHECK_MESSAGE(base::contains(g.sent(5), "this test shows what is still broken"), g.sent(5));
  CHECK(base::contains(test::read(g.d / kAttack), "TEST_CASE"));
  const auto second = g.sent(7);
  CHECK(tester_of_a_repair(second));
  CHECK_MESSAGE(base::contains(second, "looks at this repair before yours"), second);
  CHECK_MESSAGE(base::contains(second, "a ring of 3 places reads place 5"), second);
  CHECK_MESSAGE(base::contains(second, "+  return (at + 1) % ring::size();"), second);
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "ring: eight places"), t);  // both repairs are in the result
  CHECK_MESSAGE(base::contains(t, "by the size"), t);
  CHECK_MESSAGE(base::contains(t, "and growing ones"), t);
}

TEST_CASE("tried: a test of the tester that fails breaks the repair, whatever its report says (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % 8;", "eight places");
  g.tries("done", "", "all fine");
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.says({{"status", "done"}, {"fix", "again"}});
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 7);
  CHECK_MESSAGE(base::contains(g.sent(4), "turns at every size"), g.sent(4));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: a finding that no test shows goes to the worker too, who writes the test first (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.says({{"status", "failed"}, {"cause", "an empty ring divides by zero"}, {"fix", "next()"}});
  g.repairs("return ring::size() == 0 ? 0 : (at + 1) % ring::size();", "an empty ring stays at 0");
  g.tries("done", "", "rings from 0 places");
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 7);
  CHECK_MESSAGE(base::contains(g.sent(3), "an empty ring divides by zero"), g.sent(3));
  CHECK_MESSAGE(base::contains(g.sent(3), "No test shows it yet"), g.sent(3));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: a repair that never holds goes to a human as fixed in part, the test that shows it stays (ADR 0100)") {
  Ring g;
  for (int i = 0; i < 4; ++i) {
    g.repairs("return (at + 1) % 8 + " + std::to_string(i) + ";", "try " + std::to_string(i));
    g.says({{"status", "failed"}, {"cause", "way " + std::to_string(i)}, {"fix", "next()"}});
  }
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 12);
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  escalated"), t);
  CHECK_MESSAGE(base::contains(t, "fixed in part"), t);
  CHECK_MESSAGE(base::contains(t, "way 3"), t);
  for (int i = 0; i < 4; ++i) CHECK_MESSAGE(base::contains(t, "try " + std::to_string(i)), t);
  CHECK(g.tests.checks == 1);  // nothing to close: all tests did not run again
}

TEST_CASE("tried: with the tester switched off the bug closes and its ticket says that nobody tried the repair (ADR 0093, 0100)") {
  Ring g;
  g.cfg.tester_on = false;
  g.repairs("return (at + 1) % 8;", "eight places");
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 2);
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "nobody but its author tried the repair: the tester is switched off"), t);
}

TEST_CASE("tried: when no model answers the tester, the ticket waits, and the next run goes on there (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % ring::size();", "by the size");
  auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  escalated"), g.ticket());
  CHECK_MESSAGE(base::contains(g.ticket(), "nobody but its author tried it"), g.ticket());
  const auto before = g.model.calls.size();
  g.tries("done", "", "300 rings");
  r = g.start().run_ticket("T-0001");  // nothing changed since, and no --force
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == before + 2);  // neither the orchestrator nor the worker is asked again
  CHECK(tester_of_a_repair(g.sent(before)));
  CHECK_MESSAGE(base::contains(g.sent(before), "+  return (at + 1) % ring::size();"), g.sent(before));
  CHECK_MESSAGE(base::contains(g.sent(before), "by the size"), g.sent(before));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "300 rings"), t);
}

TEST_CASE("tried: a stop while the repair is tried leaves the ticket open, and the next run goes on there (ADR 0019, 0100)") {
  Ring g;
  g.repairs("return (at + 1) % 8;", "eight places");
  g.model.tool("write_file", {{"path", kAttack}, {"content", "TEST_CASE(\"turns at every size\") {}\n"}});
  g.model.then([&](const models::Request&) {
    base::request_cancel();
    return test::tool_response("read_file", {{"path", "blocks/ring/impl/ring.cpp"}});
  });
  auto r = g.bug();
  base::reset_cancel();
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  CHECK_MESSAGE(base::contains(g.ticket(), "status  open"), g.ticket());
  CHECK(g.model.calls.size() == 4);
  g.says({{"status", "failed"}, {"cause", "a ring of 3 places"}, {"fix", "next()"}});  // the test it wrote before the stop fails: not "as before the ticket"
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.says({{"status", "done"}, {"fix", "again"}});
  r = g.start().run_ticket("T-0001");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 8);
  CHECK(tester_of_a_repair(g.sent(4)));
  CHECK_MESSAGE(base::contains(g.sent(5), "a ring of 3 places"), g.sent(5));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: a run that ended with a broken repair goes on with its worker, and its failing test is no failure of before (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % 8;", "eight places");
  g.tries("failed", "a ring of 3 places reads place 5", "next()");
  g.model.then([&](const models::Request&) {
    base::request_cancel();
    return test::tool_response("read_file", {{"path", "impl/ring.cpp"}});
  });
  auto r = g.bug();
  base::reset_cancel();
  REQUIRE_FALSE(r);
  const auto before = g.model.calls.size();
  g.repairs("return (at + 1) % 9;", "nine places");  // fails its test, so this is no repair yet
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.says({{"status", "done"}, {"fix", "again"}});
  r = g.start().run_ticket("T-0001");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == before + 5);
  CHECK_MESSAGE(base::contains(g.sent(before), "a ring of 3 places reads place 5"), g.sent(before));
  CHECK(tester_of_a_repair(g.sent(before + 4)));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: a worker that finds the test wrong is heard by the tester, not overruled by it (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % 8;", "eight places");
  g.tries("failed", "a ring of 3 places reads place 5", "next()");
  g.says({{"status", "needs_tester"}, {"cause", "no ring has 3 places, the card says 8"}, {"fix", ""}});
  g.model.tool("write_file", {{"path", kAttack}, {"content", "// rings of 8 places, size() of them\n"}});
  g.says({{"status", "done"}, {"fix", "the worker is right, my test asked for a ring that does not exist"}});
  g.tests.fn = [&](const std::vector<std::string>&) {
    const auto test = there(g.d / kAttack);
    return test.empty() || base::contains(test, "of 8 places") ? whole() : fails("ring", "unit: turns at every size (" + kAttack + ":3)");
  };
  g.tests.check_fn = [&] { return g.tests.fn({}); };
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 7);
  CHECK(tester_of_a_repair(g.sent(5)));
  CHECK_MESSAGE(base::contains(g.sent(5), "no ring has 3 places, the card says 8"), g.sent(5));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "eight places"), t);
}

TEST_CASE("tried: a tester that writes no test is asked once more, a tier higher, and then the ticket says so (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.says({{"status", "done"}, {"fix", "looks right"}});
  g.says({{"status", "done"}, {"fix", "a word in a message, nothing to run"}});
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 4);
  CHECK(tester_of_a_repair(g.sent(3)));
  CHECK_MESSAGE(base::contains(g.sent(3), "wrote no test"), g.sent(3));
  CHECK(g.tier(3) == agents::next_tier(g.tier(2)));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "a word in a message, nothing to run"), t);
  CHECK_MESSAGE(base::contains(t, "without a test"), t);
}

TEST_CASE("tried: tests that do not build say nothing about the repair, the tester is asked once more (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.tries("done", "", "", "TEST_CASE(\"turns\") { nothing_like_this(); }\n");
  g.tries("done", "", "200 rings");
  g.tests.fn = [&](const std::vector<std::string>&) {
    if (!base::contains(there(g.d / kAttack), "nothing_like_this")) return whole();
    build::TestRun r;
    r.broken = {"ring"};
    r.build_summary = kAttack + ":1:26: error: 'nothing_like_this' was not declared in this scope";
    r.text = "build failed\n" + r.build_summary + "\n";
    return r;
  };
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 6);
  CHECK(tester_of_a_repair(g.sent(4)));
  CHECK_MESSAGE(base::contains(g.sent(4), "was not declared in this scope"), g.sent(4));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: tests that hang after the repair was tried break it (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % 8;", "eight places");
  g.tries("failed", "", "");
  g.tests.fn = [&](const std::vector<std::string>&) {
    if (g.state().ok) return whole();
    build::TestRun r;
    r.build_ok = true;
    r.cut = "it wrote nothing for 600 s";
    r.text = "tests NOT FINISHED: it wrote nothing for 600 s\nthe reader waits for place 3\n";
    return r;
  };
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.says({{"status", "done"}, {"fix", "again"}});
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 7);
  CHECK_MESSAGE(base::contains(g.sent(4), "the reader waits for place 3"), g.sent(4));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: another bug the tester meets on the way gets a ticket of its own (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.model.tool("write_file", {{"path", kAttack}, {"content", "TEST_CASE(\"turns\") {}\n"}});
  g.says({{"status", "done"}, {"fix", "300 rings"}, {"left", {{{"block", "player"}, {"what", "the player starts at place 6"}}}}});
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto other = g.ticket("T-0002");
  CHECK_MESSAGE(base::contains(other, "the player starts at place 6"), other);
  CHECK_MESSAGE(base::contains(other, "block player"), other);
  CHECK_MESSAGE(base::contains(other, "status  open"), other);
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
  CHECK_MESSAGE(base::contains(g.ticket(), "T-0002"), g.ticket());
}

TEST_CASE("tried: what the check of the whole project had repaired is tried again before the bug closes (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.tries("done", "", "300 rings");
  // The player fails with the repair until the repair agent changes the ring once more.
  g.tests.check_fn = [&] {
    const auto code = test::read(g.d / "blocks/ring/impl/ring.cpp");
    return !base::contains(code, "size()") || base::contains(code, "wide") ? whole() : fails("player", "unit: plays on");
  };
  g.model.tool("write_file", {{"path", kAttack}, {"content", "// nothing\n"}});  // refused here as well
  g.model.tool("write_file", {{"path", "blocks/ring/impl/ring.cpp"}, {"content", "int next(int at) { return (at + 1) % size(); }  // wide\n"}});
  g.model.tool("report", report("fixed", "a wide ring"));
  g.says({{"status", "done"}, {"fix", "300 wide rings"}});
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 8);
  CHECK(base::contains(g.sent(4), "You are the REPAIR agent"));
  CHECK_MESSAGE(base::contains(g.sent(5), "this test shows what is still broken"), g.sent(5));
  CHECK(tester_of_a_repair(g.sent(7)));
  CHECK_MESSAGE(base::contains(g.sent(7), "// wide"), g.sent(7));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "300 wide rings"), t);
}

TEST_CASE("tried: a bug the orchestrator places is tried too, by a tester no weaker than its worker (ADR 0100)") {
  Ring g;
  g.cfg.roles["tester"] = "cheap";
  g.cfg.roles["worker"] = "strong";
  g.model.tool("dispatch", dispatch("ring"));
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.tries("done", "", "300 rings");
  const auto r = g.bug("");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 5);
  CHECK(g.tier(1) == "strong");
  CHECK(g.tier(3) == "strong");
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

// karkas.toml of the mode mcp needs no [models.*]: its client answers for every tier.
TEST_CASE("tried: without models in karkas.toml the mode mcp has the repair tried and made again at the same tiers (ADR 0024, 0100)") {
  Ring g;
  g.cfg.agents_mode = "mcp";
  g.cfg.models.clear();
  g.repairs("return (at + 1) % 8;", "one more place");
  g.tries("failed", "a ring of nine leaves the last one out", "rings of 1 to 64");
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.tries("done", "", "300 rings");
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 8);
  CHECK(g.tier(0) == "cheap");
  CHECK(g.tier(2) == "medium");  // who tries it: never below
  CHECK(g.tier(4) == "medium");  // the next repair: one above its author
  CHECK(g.tier(6) == "medium");
}

TEST_CASE("tried: a model pinned for the tester of the block stays, however strong the worker was (ADR 0011, 0100)") {
  Ring g;
  g.cfg.block_tiers["ring"] = "cheap";
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.tries("done", "", "300 rings");
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 4);
  CHECK(g.tier(0) == "cheap");
  CHECK(g.tier(2) == "cheap");
}

// Karkas on its own source: the cards and the files of thirty blocks around the repair took the room of its code, for a client shows 50,000
// characters of a turn and the middle goes.
TEST_CASE("tried: in a large project the turn a client shows holds the code of the repair, the blocks around it are a line each (ADR 0085, 0100)") {
  Ring g;
  g.cfg.agents_mode = "mcp";
  for (int i = 100; i < 160; ++i) {
    const auto id = fmt::format("user{}", i);
    g.card(id, "kind leaf\nthread any\nfn at() -> int\ncall ring:next\nnote " + std::string(400, 'n') + "\n");
    for (int f = 0; f < 8; ++f) test::write(g.d / fmt::format("blocks/{}/impl/a_part_of_it_{}.cpp", id, f), "int x() { return 1; }\n");
  }
  std::string rest;
  for (int i = 100; i < 600; ++i) rest += fmt::format("int place_{}() {{ return {}; }}\n", i, i);
  test::write(g.d / "blocks/ring/api/places.hpp", "#pragma once\n" + rest);  // comes before the file that changed
  const auto code = [&](const std::string& size) { return "#include \"ring.hpp\"\nint ring::next(int at) {\n  return (at + 1) % " + size + ";\n}\n" + rest; };
  test::write(g.d / "blocks/ring/impl/ring.cpp", code("7"));
  g.model.tool("write_file", {{"path", "impl/ring.cpp"}, {"content", code("ring::size()")}});
  g.says({{"status", "fixed"}, {"cause", "one place too few"}, {"fix", "by the size"}, {"files", "impl/ring.cpp"}, {"api", "unchanged"}});
  g.tries("done", "", "300 rings");
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 4);
  const auto asked = g.sent(2);
  REQUIRE(tester_of_a_repair(asked));
  CHECK_MESSAGE(asked.size() < 42'000, asked.size());  // the tools and the frame come to it
  CHECK_MESSAGE(base::contains(asked, "=== blocks/ring/impl/ring.cpp\n#include"), asked);
  CHECK_MESSAGE(base::contains(asked, "=== blocks/ring/api/places.hpp ("), asked);
  for (int i = 100; i < 160; ++i) CHECK_MESSAGE(base::contains(asked, fmt::format("user{}", i)), i);
}

TEST_CASE("tried: a feature has its own testers, nobody tries to break it (ADR 0100)") {
  Ring g;
  g.model.tool("write_file", {{"path", "impl/ring.cpp"}, {"content", "int next(int at) { return at + 2; }\n"}});
  g.model.tool("report", report("done", "two places at once"));
  g.model.tool("close", {{"verdict", "done"}});
  const auto r = g.start().task("two places at once", "ring");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 3);
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: one agent for a small project has its repair tried, and gets back what broke it (ADR 0092, 0100)") {
  Site g;
  g.cfg.one_session_blocks = 12;
  g.cfg.test_command = "node --test";
  const std::string attack = "blocks/gallery/tests/unit/attack.test.js";
  const auto state = [&](const std::vector<std::string>& = {}) {
    const bool holds = !std::filesystem::exists(g.d / attack) || base::contains(test::read(g.d / "blocks/gallery/gallery.js"), "empty");
    return holds ? whole() : fails("gallery", "unit: attack.test.js: shows no pictures at all");
  };
  g.tests.fn = state;
  g.tests.check_fn = [&] { return state(); };
  const auto writes = [&](const std::string& path, const std::string& text) { g.model.tool("write_file", {{"path", path}, {"content", text}}); };
  writes("blocks/gallery/gallery.js", "var gallery = { render: function (root) { return root.pigs[0]; } };\n");
  g.model.tool("report", report("fixed", "the first pig"));
  writes(attack, "test('shows no pictures at all', () => {});\n");
  g.model.tool("report", {{"status", "failed"}, {"cause", "no pigs, no page"}, {"fix", "pigs[0]"}, {"files", {attack}}});
  writes("blocks/gallery/gallery.js", "var gallery = { render: function (root) { return root.pigs[0] || 'empty'; } };\n");
  g.model.tool("report", report("fixed", "an empty page"));
  g.model.tool("report", {{"status", "done"}, {"fix", "0 to 40 pigs"}});
  const auto r = g.start().debug("the page shows no pig", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 7);
  CHECK(tester_of_a_repair(g.sent(2)));
  CHECK_MESSAGE(base::contains(g.sent(2), "blocks/gallery/tests/unit/"), g.sent(2));
  CHECK(base::contains(g.sent(4), "You are the BUILDER"));
  CHECK_MESSAGE(base::contains(g.sent(4), "no pigs, no page"), g.sent(4));
  CHECK(tester_of_a_repair(g.sent(6)));
  CHECK_MESSAGE(base::contains(*r, "status  closed"), *r);
  CHECK_MESSAGE(base::contains(*r, "0 to 40 pigs"), *r);
}

TEST_CASE("tried: in a project that runs no tests the repair is tried by reading (ADR 0100)") {
  Site g;
  g.model.tool("write_file", {{"path", "gallery.js"}, {"content", "var gallery = { render: function (root) { return root.pigs; } };\n"}});
  g.model.tool("report", report("fixed", "the pigs"));
  g.model.tool("write_file", {{"path", "blocks/gallery/tests/unit/pigs.test.js"}, {"content", "1;\n"}});  // nobody would run it
  g.model.tool("report", {{"status", "done"}, {"fix", "read every caller"}});
  const auto r = g.start().debug("the page shows no pig", {}, "human", "gallery");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 4);
  CHECK_MESSAGE(base::contains(g.sent(3), "you write nothing here"), g.sent(3));
  CHECK(tester_of_a_repair(g.sent(2)));
  CHECK_MESSAGE(base::contains(g.sent(2), "no command of this project runs tests"), g.sent(2));
  CHECK_MESSAGE(base::contains(*r, "status  closed"), *r);
  CHECK_MESSAGE(base::contains(*r, "read every caller"), *r);
}

TEST_CASE("tried: the repair of an imported block is tried in the project's own test folder, by its own command (ADR 0029, 0100)") {
  Setup g;
  const std::string attack = "tests/ring_attack.txt";
  test::write(g.d / "project.ksl", "@project old\nlang cpp\nbuild cmake-ninja\nstd c++20\ntest doctest\nidea plays sound\n");
  test::write(g.d / "CMakeLists.txt", "project(old)\n");
  test::write(g.d / "src/ring.cpp", "int next(int at) { return (at + 1) % 7; }\n");
  test::write(g.d / "tests/plays.txt", "given a ring\nexpect sound\n");
  g.card("ring", "kind leaf\nthread any\nfiles src/ring.cpp\n");
  g.card("player", "kind entry\nthread main\nfiles src/main.cpp\n");
  test::write(g.d / "src/main.cpp", "int next(int);\nint main() { return next(6); }\n");
  g.cfg.test_dir = "tests";
  g.cfg.test_command = "true";
  std::vector<std::string> listed;  // what the test command gets as KK_TEST_FILES
  g.tests.fn = [&](const std::vector<std::string>&) {
    listed.push_back(there(g.d / ".karkas/cache/ticket_tests.txt"));
    if (!std::filesystem::exists(g.d / attack) || base::contains(test::read(g.d / "src/ring.cpp"), "size()")) return whole();
    return build::TestRun{true, false, "", {}, "build ok\nFAIL " + attack + ": place 5 of 3\n"};
  };
  const auto repairs = [&](const std::string& code) {
    g.model.tool("write_file", {{"path", "src/ring.cpp"}, {"content", code}});
    g.model.tool("report", {{"status", "fixed"}, {"cause", "one place too few"}, {"fix", code}, {"files", "src/ring.cpp"}, {"api", "unchanged"}});
  };
  repairs("int next(int at) { return (at + 1) % 8; }\n");
  g.model.tool("write_file", {{"path", attack}, {"content", "given a ring of 3\nexpect sound\n"}});
  g.model.tool("test", json::object());
  g.model.tool("report", {{"status", "failed"}, {"cause", "place 5 of 3"}, {"fix", "next()"}, {"files", {attack}}});
  repairs("int next(int at) { return (at + 1) % 9; }\n");       // its test fails still: the worker gets it once more, no tester before that
  repairs("int next(int at) { return (at + 1) % size(); }\n");
  g.model.tool("report", {{"status", "done"}, {"fix", "rings of 0 to 512"}});
  const auto r = g.start().debug("the ring leaves a frame out", {}, "human", "ring");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 10);
  const auto asked = g.sent(2);
  CHECK(tester_of_a_repair(asked));
  for (const char* said : {"the project's test folder: tests", "given a ring\nexpect sound", "-int next(int at) { return (at + 1) % 7; }"}) CHECK_MESSAGE(base::contains(asked, said), said << "\n" << asked);
  CHECK_MESSAGE(base::contains(listed[1], "since="), listed[1]);  // the test it is writing runs in its session
  CHECK_MESSAGE(base::contains(listed.back(), attack), listed.back());
  CHECK(base::contains(g.sent(5), "place 5 of 3"));
  CHECK_FALSE(tester_of_a_repair(g.sent(7)));
  CHECK_MESSAGE(base::contains(g.sent(7), "place 5 of 3"), g.sent(7));
  CHECK(tester_of_a_repair(g.sent(9)));
  CHECK_MESSAGE(base::contains(*r, "status  closed"), *r);
  CHECK(test::read(g.d / attack) == "given a ring of 3\nexpect sound\n");  // no tester was asked to bring it in line with the code
}

TEST_CASE("tried: files that are no text are named, not shown, to who tries the repair (ADR 0100)") {
  Ring g;
  test::write(g.d / "blocks/ring/impl/old.cpp", "// gr\xf6\xdf" "e\nint old() { return 7; }\n");  // an old one-byte encoding
  test::write(g.d / "blocks/ring/impl/wave.bin", std::string("RIFF\0\1", 6));
  g.model.tool("write_file", {{"path", "impl/old.cpp"}, {"content", "int old() { return 8; }\n"}});
  g.model.tool("write_file", {{"path", "impl/wave.bin"}, {"content", "RIFF"}});
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.tries("done", "", "300 rings");
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 6);
  const auto asked = g.sent(4);
  CHECK(tester_of_a_repair(asked));
  CHECK_MESSAGE(base::contains(asked, "-int old() { return 7; }"), asked);
  CHECK_MESSAGE(base::contains(asked, "=== blocks/ring/impl/wave.bin (ring)\nchanged; it is no text"), asked);
}

TEST_CASE("tried: tests that do not build after the second look either go, the tests that were there are as they were (ADR 0100)") {
  Ring g;
  const std::string mine = "blocks/ring/tests/unit/ring_test.cpp";
  test::write(g.d / mine, "TEST_CASE(\"one round\") {}\n");
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.model.tool("write_file", {{"path", mine}, {"content", "TEST_CASE(\"one round\") { nothing_like_this(); }\n"}});
  g.tries("done", "", "", "TEST_CASE(\"turns\") { nothing_like_this(); }\n");
  g.tries("done", "", "", "TEST_CASE(\"turns\") { nothing_like_this(1); }\n");
  g.tests.fn = [&](const std::vector<std::string>&) {
    if (!base::contains(there(g.d / kAttack) + there(g.d / mine), "nothing_like_this")) return whole();
    build::TestRun r;
    r.broken = {"ring"};
    r.build_summary = kAttack + ":1:23: error: 'nothing_like_this' was not declared in this scope";
    r.text = "build failed\n" + r.build_summary + "\n";
    return r;
  };
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 7);
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  escalated"), t);
  CHECK_MESSAGE(base::contains(t, "its tests do not build"), t);
  CHECK_FALSE(std::filesystem::exists(g.d / kAttack));
  CHECK(there(g.d / mine) == "TEST_CASE(\"one round\") {}\n");
  CHECK(base::contains(there(g.d / "blocks/ring/impl/ring.cpp"), "size()"));  // the repair stays
}

TEST_CASE("tried: a tester that comes to no end is followed by another one, then its tests have the word (ADR 0100)") {
  Ring g;
  g.cfg.max_steps_worker = 2;
  g.cfg.max_steps_tester = 2;
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.model.tool("write_file", {{"path", kAttack}, {"content", "TEST_CASE(\"turns\") {}\n"}});
  for (int i = 0; i < 3; ++i) g.model.tool("read_file", {{"path", "blocks/player/impl/main.cpp"}});
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 6);
  CHECK(tester_of_a_repair(g.sent(4)));
  CHECK_MESSAGE(base::contains(g.sent(4), "it came to no end"), g.sent(4));
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "came to no end (max_steps), its tests pass: " + kAttack), t);
}

TEST_CASE("tried: a test that was being written when the run was stopped is no broken build of before (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % 8;", "eight places");
  g.model.tool("write_file", {{"path", kAttack}, {"content", "TEST_CASE(\"tur"}});
  g.model.then([&](const models::Request&) {
    base::request_cancel();
    return test::tool_response("read_file", {{"path", "blocks/ring/impl/ring.cpp"}});
  });
  g.tests.check_fn = [&] {
    if (there(g.d / kAttack) != "TEST_CASE(\"tur") return g.state();
    build::TestRun r;
    r.broken = {"ring"};
    r.errors = {kAttack + ":1:11: error: missing terminating \" character"};
    r.build_summary = r.errors.front();
    return r;
  };
  auto r = g.bug();
  base::reset_cancel();
  REQUIRE_FALSE(r);
  const auto before = g.model.calls.size();
  g.tries("done", "", "all fine");  // it says so, and its test fails: that is seen only when the ring counts as whole before this run
  g.repairs("return (at + 1) % ring::size();", "by the size");
  g.says({{"status", "done"}, {"fix", "again"}});
  r = g.start().run_ticket("T-0001");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == before + 5);
  CHECK_MESSAGE(base::contains(g.sent(before + 2), "does not hold"), g.sent(before + 2));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: a repair over two blocks is tried as one, with the tests of both (ADR 0086, 0100)") {
  Ring g;
  g.model.tool("dispatch", dispatch("ring"));
  g.model.tool("write_file", {{"path", "impl/ring.cpp"}, {"content", "int next(int at) { return (at + 1) % size(); }\n"}});
  g.model.tool("report", {{"status", "fixed"}, {"cause", "one place too few"}, {"fix", "by the size"}, {"files", "impl/ring.cpp"}, {"left", {{{"block", "player"}, {"what", "start at place 0"}}}}});
  g.model.tool("dispatch", dispatch("player"));
  g.model.tool("write_file", {{"path", "impl/main.cpp"}, {"content", "int main() { return ring::next(0); }\n"}});
  g.model.tool("report", report("fixed", "starts at 0"));
  g.model.tool("close", {{"verdict", "done"}});
  g.says({{"status", "done"}, {"fix", "both"}});
  g.says({{"status", "done"}, {"fix", "both, by reading"}});
  const auto r = g.start().debug("the ring leaves a frame out", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  std::size_t look = 0;
  while (look < g.model.calls.size() && !tester_of_a_repair(g.sent(look))) ++look;
  REQUIRE(look < g.model.calls.size());
  const auto asked = g.sent(look);
  for (const char* said : {"=== blocks/ring/impl/ring.cpp (ring)", "=== blocks/player/impl/main.cpp (player)", "by the size", "starts at 0", "blocks/player/tests/unit/ or blocks/ring/tests/unit/"}) {
    CHECK_MESSAGE(base::contains(asked, said), said << "\n" << asked);
  }
  CHECK(g.tests.calls.back() == std::vector<std::string>{"player", "ring"});
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("tried: one agent whose tests fail has them repaired first, then its repair is tried (ADR 0085, 0092, 0100)") {
  Site g;
  g.cfg.one_session_blocks = 12;
  g.cfg.test_command = "node --test";
  const std::string page = "blocks/gallery/gallery.js";
  const auto state = [&](const std::vector<std::string>& = {}) { return base::contains(there(g.d / page), "pigs[") ? fails("gallery", "unit: shows the pigs") : whole(); };
  g.tests.fn = state;
  g.tests.check_fn = [&] { return state(); };
  g.model.tool("write_file", {{"path", page}, {"content", "var gallery = { render: function (root) { return root.pigs[; } };\n"}});
  g.model.tool("report", report("fixed", "the first pig"));
  g.model.tool("write_file", {{"path", page}, {"content", "var gallery = { render: function (root) { return root.pigs; } };\n"}});
  g.model.tool("report", report("fixed", "all pigs"));
  g.model.tool("write_file", {{"path", "blocks/gallery/tests/unit/attack.test.js"}, {"content", "test('no pigs', () => {});\n"}});
  g.model.tool("report", {{"status", "done"}, {"fix", "0 to 40 pigs"}});
  const auto r = g.start().debug("the page shows no pig", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 6);
  CHECK(base::contains(g.sent(2), "You are the REPAIR agent"));
  CHECK(tester_of_a_repair(g.sent(4)));
  CHECK_MESSAGE(base::contains(g.sent(4), "return root.pigs; }"), g.sent(4));
  CHECK_MESSAGE(base::contains(*r, "status  closed"), *r);
}

TEST_CASE("tried: the one agent of a small project goes on with what broke its repair, in a later run too (ADR 0092, 0100)") {
  Site g;
  g.cfg.one_session_blocks = 12;
  g.cfg.test_command = "node --test";
  g.model.tool("write_file", {{"path", "blocks/gallery/gallery.js"}, {"content", "var gallery = { render: function (root) { return root.pigs[0]; } };\n"}});
  g.model.tool("report", report("fixed", "the first pig"));
  g.model.tool("report", {{"status", "failed"}, {"cause", "no pigs, no page"}, {"fix", "pigs[0]"}});
  g.model.then([&](const models::Request&) {
    base::request_cancel();
    return test::tool_response("read_file", {{"path", "blocks/gallery/gallery.js"}});
  });
  auto r = g.start().debug("the page shows no pig", {});
  base::reset_cancel();
  REQUIRE_FALSE(r);
  const auto before = g.model.calls.size();
  g.model.tool("report", {{"status", "failed"}, {"cause", "I cannot"}});
  g.model.tool("escalate", {{"note", "enough"}});
  r = g.start().run_ticket("T-0001");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() > before);
  CHECK(base::contains(g.sent(before), "You are the BUILDER"));
  CHECK_MESSAGE(base::contains(g.sent(before), "no pigs, no page"), g.sent(before));
}

TEST_CASE("tried: what is kept for the look goes with a ticket that was closed by hand (ADR 0100)") {
  Ring g;
  g.repairs("return (at + 1) % ring::size();", "by the size");
  REQUIRE(g.bug());  // no model answers the tester
  const auto kept = g.d / ".karkas/cache/before/T-0001.json";
  REQUIRE(std::filesystem::exists(kept));
  const auto file = g.d / ".karkas/tickets/T-0001.ksl";
  test::write(file, base::replace_all(test::read(file), "status  escalated", "status  closed"));
  REQUIRE(g.bug());  // another bug, nobody answers
  CHECK_FALSE(std::filesystem::exists(kept));
}

// --- what is left of a bug stays in its ticket -------------------------------------------------

TEST_CASE("rest: what is left of a bug in the worker's own block is repaired in its session, before anybody tries it (ADR 0100)") {
  Ring g;
  const json leaves = {{"status", "fixed"}, {"cause", "one place too few"}, {"fix", "next() by the size"}, {"files", "impl/ring.cpp"},
                       {"left", {{{"block", "ring"}, {"what", "prev() has the same mistake"}}}}};
  g.model.tool("write_file", {{"path", "impl/ring.cpp"}, {"content", "int next(int at) { return (at + 1) % size(); }\n"}});
  g.says(leaves);  // refused: it is its own
  g.repairs("return (at + 1) % ring::size();", "next() and prev() by the size");
  g.says({{"status", "done"}, {"fix", "both ways"}});
  g.says({{"status", "done"}, {"fix", "both ways, by reading"}});
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(base::contains(g.sent(2), "left names ring, which is yours"), g.sent(2));
  REQUIRE(g.model.calls.size() == 6);
  CHECK(tester_of_a_repair(g.sent(4)));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}

TEST_CASE("rest: a worker that cannot repair what is left hands it to a stronger one in the same ticket (ADR 0100)") {
  Ring g;
  const json leaves = {{"status", "fixed"}, {"cause", "one place too few"}, {"fix", "next() by the size"}, {"files", "impl/ring.cpp"},
                       {"left", {{{"block", "ring"}, {"what", "prev() has the same mistake"}}}}};
  g.model.tool("write_file", {{"path", "impl/ring.cpp"}, {"content", "int next(int at) { return (at + 1) % size(); }\n"}});
  g.says(leaves);
  g.says(leaves);  // it stays with it
  g.repairs("return (at + 1) % ring::size();", "prev() by the size as well");
  g.says({{"status", "done"}, {"fix", "both ways"}});
  g.says({{"status", "done"}, {"fix", "both ways, by reading"}});
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 7);
  const auto again = g.sent(3);
  CHECK_FALSE_MESSAGE(tester_of_a_repair(again), again);
  CHECK_MESSAGE(base::contains(again, "prev() has the same mistake"), again);
  CHECK_MESSAGE(base::contains(again, "is not whole"), again);
  CHECK(g.tier(3) == agents::next_tier(g.tier(0)));
  CHECK(tester_of_a_repair(g.sent(5)));  // one look at the whole of it
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  closed"), t);
  CHECK_MESSAGE(base::contains(t, "next() by the size"), t);
  CHECK_MESSAGE(base::contains(t, "prev() by the size as well"), t);
}

TEST_CASE("rest: a bug that nobody repairs whole ends as fixed in part, with what is left (ADR 0100)") {
  Ring g;
  for (int i = 0; i < 4; ++i) {
    const json leaves = {{"status", "fixed"}, {"cause", "one place too few"}, {"fix", "a part"}, {"files", "impl/ring.cpp"},
                         {"left", {{{"block", "ring"}, {"what", "prev() has the same mistake"}}}}};
    g.model.tool("write_file", {{"path", "impl/ring.cpp"}, {"content", "int next(int at) { return (at + 1) % " + std::to_string(8 + i) + "; }\n"}});
    g.says(leaves);
    g.says(leaves);
  }
  const auto r = g.bug();
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(g.model.calls.size() == 12);
  const auto t = g.ticket();
  CHECK_MESSAGE(base::contains(t, "status  escalated"), t);
  CHECK_MESSAGE(base::contains(t, "fixed in part"), t);
  CHECK_MESSAGE(base::contains(t, "prev() has the same mistake"), t);
  CHECK_FALSE_MESSAGE(base::contains(t, "status  fixed"), t);
}

TEST_CASE("rest: what one agent leaves of its bug goes to its next session, a tier higher (ADR 0092, 0100)") {
  Site g;
  g.cfg.one_session_blocks = 12;
  g.cfg.test_command = "node --test";
  g.tests.check_fn = states({whole()});
  const std::string page = "blocks/gallery/gallery.js";
  auto leaves = report("fixed", "shows the pigs");
  leaves["left"] = json::array({{{"block", "gallery"}, {"what", "the pigs go when the window grows"}}});
  g.model.tool("write_file", {{"path", page}, {"content", "var gallery = { render: function (root) { return root.pigs; } };\n"}});
  g.model.tool("report", leaves);  // refused
  g.model.tool("report", leaves);
  g.model.tool("write_file", {{"path", page}, {"content", "var gallery = { render: function (root) { return root.all_pigs; } };\n"}});
  g.model.tool("report", report("fixed", "at every size"));
  g.model.tool("report", {{"status", "done"}, {"fix", "all sizes"}});
  g.model.tool("report", {{"status", "done"}, {"fix", "all sizes, by reading"}});
  const auto r = g.start().debug("the page shows no pig", {});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(g.model.calls.size() == 7);
  CHECK_MESSAGE(base::contains(g.sent(2), "left names gallery, which is yours"), g.sent(2));
  CHECK_MESSAGE(base::contains(g.sent(3), "You are the BUILDER"), g.sent(3));
  CHECK_MESSAGE(base::contains(g.sent(3), "the pigs go when the window grows"), g.sent(3));
  CHECK(g.model.calls[3].tier == agents::next_tier(g.model.calls[0].tier));
  CHECK_MESSAGE(base::contains(g.ticket(), "status  closed"), g.ticket());
}
