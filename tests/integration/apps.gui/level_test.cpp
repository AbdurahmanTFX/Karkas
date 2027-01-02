// Moving between the levels of a project (docs/adr/0101): what is known is shown at once, whatever is being read meanwhile.
#include <doctest/doctest.h>

#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "kk/analysis/db.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/config.hpp"
#include "kk/project/tickets.hpp"
#include "kk/test/code_project.hpp"
#include "kk/test/support.hpp"
#include "kk/test/toy_words.hpp"
#include "wait_for.hpp"

using namespace kk;
using test::wait_for;

namespace {

void two_levels(const test::TempDir& p) {
  test::write(p / "project.ksl", "@project post\nlang    python\n");
  test::write(p / "blocks/app/block.ksl", "@block app\npurpose starts the program\nkind    entry\nthread  main\n");
  test::write(p / "blocks/app/main.py", "print('ready')\n");
  test::write(p / "blocks/kit/block.ksl", "@block kit\npurpose what the program is made of\nkind    group\n");
  for (const std::string name : {"one", "two"}) {
    test::write(p / ("blocks/kit/" + name + "/block.ksl"), "@block kit." + name + "\npurpose counts\nkind    leaf\nthread  main\nfn      count(n) -> int\n");
    test::write(p / ("blocks/kit/" + name + "/" + name + ".py"), "def count(n: int) -> int:\n    return n\n");
  }
}

gui::Request at(const std::string& level) {
  gui::Request r;
  r.scope = r.selected = level;
  return r;
}

}  // namespace

TEST_CASE("window: another level is shown while the project is still being read") {
  const test::TempDir p;
  two_levels(p);
  gui::Worker w(p.path(), project::Config{}, [] {});
  w.set_request(at(""));
  const auto top = wait_for(w, [](const gui::Model& x) { return x.snap && x.settled; });
  REQUIRE(top);
  CHECK(top->graph.nodes.size() == 2);
  {
    auto other = analysis::Db::open(p / ".karkas/index.db");
    REQUIRE(other);
    REQUIRE(other->begin());  // another program writes the index: a reading waits for it, half a minute if need be
    test::write(p / "blocks/app/main.py", "print('changed')\n");
    w.reindex();
    w.set_request(at("kit"));
    const auto m = wait_for(w, [](const gui::Model& x) { return x.req.scope == "kit"; }, std::chrono::seconds(8));
    other->rollback();
    REQUIRE(m);
    CHECK(m->graph.nodes.size() == 2);
    CHECK(m->graph.nodes[0].id == "kit.one");
    CHECK(m->card_text.starts_with("@block kit\n"));
    CHECK(m->snap == top->snap);  // as it was known
    CHECK_FALSE(m->settled);
  }
  const auto after = wait_for(w, [](const gui::Model& x) { return x.settled; });
  REQUIRE(after);
  CHECK(after->req.scope == "kit");
  CHECK(after->snap != top->snap);
}

TEST_CASE("window: a project that did not change is not read again for another level") {
  const test::TempDir p;
  two_levels(p);
  gui::Worker w(p.path(), project::Config{}, [] {});
  w.set_request(at(""));
  const auto top = wait_for(w, [](const gui::Model& x) { return x.snap && x.settled; });
  REQUIRE(top);
  w.set_request(at("kit"));
  const auto kit = wait_for(w, [](const gui::Model& x) { return x.req.scope == "kit"; });
  REQUIRE(kit);
  CHECK(kit->snap == top->snap);
  CHECK(kit->settled);
  CHECK(kit->reading == top->reading);  // what the panels read of the project they keep as long as this is the same
  CHECK(kit->schema == top->schema);
  CHECK(kit->tickets == top->tickets);
}

TEST_CASE("window: which tickets are held up by others comes with the project") {
  const test::TempDir p;
  two_levels(p);
  project::TicketStore store(p.path());
  REQUIRE(store.create(project::TicketKind::Feature, "human", "count by twos", {}));
  REQUIRE(store.create(project::TicketKind::Feature, "human", "count by threes", {}));
  REQUIRE(store.set_links("T-0002", {"T-0001"}, ""));
  gui::Worker w(p.path(), project::Config{}, [] {});
  w.set_request(at(""));
  auto m = wait_for(w, [](const gui::Model& x) { return x.snap && x.settled; });
  REQUIRE(m);
  CHECK(m->tickets->ready == 1);
  CHECK(m->tickets->waits_for == std::map<std::string, std::string>{{"T-0002", "T-0001"}});
  REQUIRE(store.set_status("T-0001", project::TicketStatus::Closed));
  w.reindex();
  m = wait_for(w, [](const gui::Model& x) { return x.settled && x.tickets->waits_for.empty(); });
  REQUIRE(m);
  CHECK(m->tickets->ready == 1);
}

TEST_CASE("window: the promises come with the level once they were read") {
  test::CodeProject p({{"words.ksl", test::words_ksl("type data \"anything\"\ntype table is=data \"what symbols are read with\"\n")},
                       {"lib/block.ksl", "@block lib\npurpose reads tables\nkind    leaf\nthread  any\nfn      build_table(n) -> int\n"},
                       {"lib/api/lib.hpp", "#pragma once\nint build_table(int n);\n"},
                       {"lib/impl/lib.cpp", "#include \"lib.hpp\"\nint build_table(int n) { return n; }\n"}});
  struct {
    std::mutex mu;
    gui::Worker* worker = nullptr;
    std::vector<std::shared_ptr<const gui::Model>> models;
  } seen;
  gui::Worker w(p.path(), project::Config{}, [&] {
    std::lock_guard lk(seen.mu);
    if (seen.worker != nullptr) seen.models.push_back(seen.worker->model());
  });
  {
    std::lock_guard lk(seen.mu);
    seen.worker = &w;
  }
  w.set_request(at(""));
  REQUIRE(wait_for(w, [](const gui::Model& x) { return x.formulas != nullptr; }));
  w.set_request(at("lib"));
  REQUIRE(wait_for(w, [](const gui::Model& x) { return x.req.selected == "lib"; }));
  std::lock_guard lk(seen.mu);
  seen.worker = nullptr;
  int of_lib = 0;
  for (const auto& m : seen.models) {
    if (m->req.selected != "lib") continue;
    ++of_lib;
    REQUIRE(m->formulas);
    CHECK(m->formulas->scope == "lib");
    CHECK_FALSE(m->formulas_come);
  }
  CHECK(of_lib > 0);
}

TEST_CASE("window: what agents see of a block is read while somebody looks at it") {
  const test::TempDir p;
  two_levels(p);
  gui::Worker w(p.path(), project::Config{}, [] {});
  auto r = at("kit.one");
  r.scope = "kit";
  w.set_request(r);
  auto m = wait_for(w, [](const gui::Model& x) { return x.snap && x.settled; });
  REQUIRE(m);
  CHECK(m->view_text.empty());
  r.agent_view = true;
  w.set_request(r);
  m = wait_for(w, [](const gui::Model& x) { return !x.view_text.empty(); });
  REQUIRE(m);
  CHECK(m->view_text.find("kit.one") != std::string::npos);
  r.selected = "kit.two";
  w.set_request(r);
  m = wait_for(w, [](const gui::Model& x) { return x.req.selected == "kit.two" && !x.view_text.empty(); });
  REQUIRE(m);
  CHECK(m->view_text.find("kit.two") != std::string::npos);
  CHECK(m->view_text.find("kit.one") == std::string::npos);
}

TEST_CASE("window: a box of uncut code says how much is in it and where, the code of others only how much (ADR 0124)") {
  const test::TempDir p;
  test::write(p / "project.ksl", "@project old\nlang    python\n");
  test::write(p / "blocks/code/block.ksl", "@block code\npurpose the code as it was found\nkind    leaf\nthread  any\nfiles   ./\nbox     open\n");
  test::write(p / "blocks/theirs/block.ksl", "@block theirs\npurpose a library\nkind    leaf\nthread  any\nfiles   libs/theirs/\nbox     closed\n");
  test::write(p / "main.py", "print('ready')\n");
  test::write(p / "lib/a.py", "def a(n: int) -> int:\n    return n\n");
  test::write(p / "libs/theirs/x.py", "X = 1\n");
  gui::Worker w(p.path(), project::Config{}, [] {});
  w.set_request(at("code"));
  const auto m = wait_for(w, [](const gui::Model& x) { return x.snap && x.settled; });
  REQUIRE(m);
  const auto* box = m->box("code");
  REQUIRE(box);
  CHECK_FALSE(box->closed);
  CHECK(box->files == 2);
  CHECK(box->lines == 3);
  REQUIRE(box->folders.size() == 2);
  CHECK(box->folders[1].path == "lib/");
  const auto* theirs = m->box("theirs");
  REQUIRE(theirs);
  CHECK(theirs->closed);
  CHECK(theirs->files == 1);
  CHECK(theirs->folders.empty());
  CHECK(m->box("nobody") == nullptr);
  CHECK(m->graph.nodes.empty());
}
