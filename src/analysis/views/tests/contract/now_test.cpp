#include <doctest/doctest.h>

#include <chrono>

#include "kk/analysis/code_files.hpp"
#include "kk/analysis/index.hpp"
#include "kk/analysis/views.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/now.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/tickets.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// A page project: two leaves and the page that uses them.
struct Site {
  test::TempDir d{"now_index"};
  std::unique_ptr<analysis::Index> idx;
  Site() {
    test::write(d / "project.ksl",
                "@project pigs\nidea    a site about pigs that opens without a server\nlang    javascript html css\n"
                "rule    no network\n");
    card("app", "entry", "the page of the site", "call    gallery:show\n");
    card("gallery", "leaf", "pictures of pigs", "fn      show(id) -> void\n");
    card("theme", "leaf", "colors of every page", "fn      apply() -> void\n");
    test::write(d / "blocks/gallery/gallery.js", "function show(id) {}\n");
    auto i = analysis::Index::open(d.path());
    REQUIRE(i);
    idx = std::move(*i);
  }
  void card(const std::string& id, const std::string& kind, const std::string& purpose, const std::string& rest) {
    test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose " + purpose + "\nkind    " + kind + "\nthread  any\n" + rest);
  }
  std::string now() {
    REQUIRE(idx->update());
    return analysis::Views(*idx).now();
  }
  void note(const project::NowNotes& n) { REQUIRE(project::note_now(d.path(), n)); }
  void tests(int pass, int total, std::vector<std::string> failures = {}) {
    auto schema = project::load_schema(d.path());
    REQUIRE(schema);
    project::TestResult r;
    r.block = "gallery";
    r.code_hash = analysis::block_test_hash(*schema, analysis::collect_code_files(*schema), "gallery");
    r.unit = {pass, total};
    r.failures = std::move(failures);
    REQUIRE(project::StateStore(d.path()).record_tests({r}));
  }
  std::string ticket(project::TicketKind kind, const std::string& text, project::TicketStatus status, const std::string& trail = {}) {
    project::TicketStore store(d.path());
    auto t = store.create(kind, "human", text, {});
    REQUIRE(t);
    if (!trail.empty()) REQUIRE(store.append_line(t->id, trail));
    REQUIRE(store.set_status(t->id, status));
    return t->id;
  }
};

// The line of `key` that holds `part`.
bool has(const std::string& text, std::string_view key, std::string_view part) {
  for (const auto& l : base::split(text, '\n')) {
    if (l.starts_with(std::string(key) + " ") && base::contains(l, part)) return true;
  }
  return false;
}
int count(const std::string& text, std::string_view key) {
  int n = 0;
  for (const auto& l : base::split(text, '\n')) n += l.starts_with(std::string(key) + " ") ? 1 : 0;
  return n;
}

}  // namespace

TEST_CASE("now: a project without notes and tickets: the goal, the state and the blocks") {
  Site s;
  auto t = s.now();
  CHECK(t.starts_with("@now pigs\n"));
  CHECK(has(t, "goal", "a site about pigs that opens without a server"));
  CHECK(has(t, "rule", "no network"));
  CHECK(has(t, "state", "3 blocks"));
  CHECK(has(t, "state", "0 errors"));
  CHECK(has(t, "state", "tests not run"));
  CHECK(has(t, "app", "the page of the site  -> gallery"));
  CHECK(has(t, "theme", "colors of every page"));
  CHECK_FALSE(base::contains(t, "colors of every page  ->"));
  CHECK(count(t, "ticket") == 0);
  CHECK(count(t, "decided") == 0);
}

TEST_CASE("now: beside an overview it says neither the goal nor the blocks again (ADR 0099)") {
  Site s;
  REQUIRE(s.idx->update());
  const auto t = analysis::Views(*s.idx).now(true);
  CHECK(t.starts_with("@now pigs\n"));
  CHECK(has(t, "rule", "no network"));
  CHECK(has(t, "state", "3 blocks"));
  CHECK(count(t, "goal") == 0);
  CHECK_FALSE(base::contains(t, "gallery"));
  CHECK_FALSE(base::contains(t, "colors of every page"));
}

TEST_CASE("now: what only the one who works knows is there, oldest first") {
  Site s;
  s.note({.decided = {"one HTML file"}, .tried = {"ES modules: not loaded from a file"}, .next = "theme.css:40 dark colors"});
  s.note({.decided = {"styles only in theme"}});
  auto t = s.now();
  CHECK(t.find("decided one HTML file") < t.find("decided styles only in theme"));
  CHECK(has(t, "tried", "ES modules: not loaded from a file"));
  CHECK(has(t, "next", "theme.css:40 dark colors"));
}

TEST_CASE("now: the state tells failing tests, where they fail, and a run older than the code") {
  Site s;
  s.tests(3, 3);
  CHECK(has(s.now(), "state", "tests 3/3"));
  test::write(s.d / "blocks/gallery/gallery.js", "function show(id) { return id; }\n");
  CHECK(has(s.now(), "state", "tests 3/3 (older than the code of gallery)"));
  s.tests(2, 3, {"unit: shows the picture (gallery_test.js:12)"});
  auto t = s.now();
  CHECK(has(t, "state", "tests 2/3 (failing: gallery)"));
  CHECK(has(t, "see", "gallery unit: shows the picture (gallery_test.js:12)"));
  CHECK(has(t, "next", "failing tests"));
}

TEST_CASE("now: errors of the check are counted, shown with file and line, and come first") {
  Site s;
  s.card("app", "entry", "the page of the site", "call    nowhere:show\n");
  auto t = s.now();
  CHECK_FALSE(has(t, "state", "check 0 errors"));
  CHECK(has(t, "see", "blocks/app/block.ksl:5"));
  CHECK(has(t, "next", "errors of the check"));
}

TEST_CASE("now: open tickets with where they are and what they wait for, what failed in them counts as tried") {
  Site s;
  auto closed = s.ticket(project::TicketKind::Feature, "a gallery", project::TicketStatus::Closed);
  auto first = s.ticket(project::TicketKind::Feature, "dark theme", project::TicketStatus::Escalated,
                        "L1 worker at=theme attempt=1 outcome=failed why=\"the page overrides the colors\"");
  auto second = s.ticket(project::TicketKind::Bug, "a picture is cut", project::TicketStatus::Open);
  REQUIRE(project::TicketStore(s.d.path()).set_links(second, {first}, ""));
  auto t = s.now();
  CHECK(has(t, "ticket", first + " escalated feature at=theme: dark theme"));
  CHECK(has(t, "ticket", second + " open bug waits=" + first + ": a picture is cut"));
  CHECK_FALSE(has(t, "ticket", closed));
  CHECK(has(t, "closed", closed + " a gallery"));
  CHECK(has(t, "tried", first + " theme: the page overrides the colors"));
  // A ticket that can run is the next step; one that waits is not.
  CHECK(count(t, "next") == 0);
  auto third = s.ticket(project::TicketKind::Feature, "sounds", project::TicketStatus::Open);
  CHECK(has(s.now(), "next", "karkas ticket run " + third));
}

TEST_CASE("now: lines about a ticket that is closed since are out of date") {
  Site s;
  auto id = s.ticket(project::TicketKind::Feature, "dark theme", project::TicketStatus::Open);
  s.note({.decided = {id + ": black background"}, .tried = {id + ": inline styles"}, .next = "run " + id});
  CHECK(has(s.now(), "next", "run " + id));
  REQUIRE(project::TicketStore(s.d.path()).set_status(id, project::TicketStatus::Closed));
  auto t = s.now();
  CHECK(has(t, "decided", "black background"));
  CHECK(count(t, "tried") == 0);
  CHECK(count(t, "next") == 0);
}

TEST_CASE("now: a change that waits for the user is said") {
  Site s;
  test::write(s.d / ".karkas/changes/C-0001.ksl",
              "@change C-0001\nfrom    mcp\nreason  a block for sounds\nstatus  pending\n--- diff\n+ @block sounds\n");
  auto t = s.now();
  CHECK(has(t, "waits", "C-0001 for the user's approval: a block for sounds"));
  CHECK(has(t, "next", "karkas approve C-0001"));
}

TEST_CASE("now: files changed since the last finished task are the work that is open") {
  Site s;
  CHECK(count(s.now(), "changed") == 0);  // no line was ever written: nothing to measure from
  s.note({.done = {"gallery"}});
  auto at = [&](const char* file, int s_from_now) {
    std::filesystem::last_write_time(s.d / file, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(s_from_now));
  };
  for (const char* f : {"blocks/gallery/gallery.js", "blocks/app/block.ksl", "blocks/gallery/block.ksl", "blocks/theme/block.ksl"}) at(f, -100);
  CHECK(count(s.now(), "changed") == 0);
  test::write(s.d / "blocks/theme/theme.css", "body {}\n");
  at("blocks/theme/theme.css", 50);
  auto t = s.now();
  CHECK(has(t, "changed", "blocks/theme/theme.css"));
  CHECK_FALSE(has(t, "changed", "gallery.js"));
  CHECK(has(t, "done", "gallery"));
}

TEST_CASE("now: at most 3000 bytes: the blocks give way first, the next step and the last lines stay") {
  Site s;
  for (int i = 0; i < 40; ++i) {
    s.card("part" + std::to_string(i), "leaf", "a part of the site with a purpose that takes a whole line of text", "");
  }
  auto blocks_only = s.now();
  CHECK(blocks_only.size() <= analysis::kNowBytes);
  CHECK(base::contains(blocks_only, "part39"));
  CHECK_FALSE(base::contains(blocks_only, "takes a whole line"));
  const std::string fill(200, 'x');
  for (int i = 0; i < 8; ++i) {
    s.note({.decided = {"d" + std::to_string(i) + fill}, .tried = {"t" + std::to_string(i) + fill}, .next = "the next step"});
  }
  auto t = s.now();
  CHECK(t.size() <= analysis::kNowBytes);
  CHECK(has(t, "next", "the next step"));
  CHECK(has(t, "decided", "d7"));
  CHECK(has(t, "tried", "t7"));
  CHECK_FALSE(has(t, "decided", "d0"));
  CHECK(base::contains(t, "kk_overview"));
}

TEST_CASE("now: many changes, tickets and errors do not push out the next step") {
  Site s;
  const std::string fill(220, 'y');
  for (int i = 1; i <= 7; ++i) {
    test::write(s.d / (".karkas/changes/C-000" + std::to_string(i) + ".ksl"),
                "@change C-000" + std::to_string(i) + "\nfrom    mcp\nreason  " + fill + "\nstatus  pending\n--- diff\n+ @block sounds\n");
    s.ticket(project::TicketKind::Bug, fill, project::TicketStatus::Open);
    s.card("bad" + std::to_string(i), "entry", "wrong", "call    nowhere" + fill + ":show\n");
  }
  s.note({.next = "the next step"});
  auto t = s.now();
  CHECK(t.size() <= analysis::kNowBytes);
  CHECK(has(t, "next", "the next step"));
  CHECK(has(t, "waits", "4 more (kk_changes)"));
  CHECK(has(t, "ticket", "2 more (kk_ready)"));
}
