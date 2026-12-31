#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "kk/analysis/views.hpp"
#include "kk/base/text.hpp"
#include "kk/test/indexed.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
namespace fs = std::filesystem;

TEST_CASE("index: full build, no-change fast path and rebuild after deleting index.db") {
  test::FixtureCopy p("wavkit");
  auto idx = open_index(p.path());
  auto first = update(*idx);
  CHECK(first.changed);
  CHECK(first.blocks == 17);
  auto second = update(*idx);
  CHECK_FALSE(second.changed);
  auto snap = idx->snapshot();
  CHECK(snap.blocks.size() == 17);
  CHECK(snap.project == "wavkit");
  CHECK(snap.top_level == std::vector<std::string>{"app", "io", "stream", "dsp", "mix", "shared"});
  auto overview = analysis::Views(*idx).overview();
  idx.reset();
  fs::remove(p / ".karkas/index.db");
  auto idx2 = open_index(p.path());
  CHECK(update(*idx2).changed);
  CHECK(analysis::Views(*idx2).overview() == overview);
  CHECK(fs::exists(p / ".karkas/.gitignore"));
}

TEST_CASE("index: a card change is picked up by the incremental update") {
  test::FixtureCopy p("wavkit");
  auto idx = open_index(p.path());
  update(*idx);
  auto card = p / "blocks/dsp/gain/block.ksl";
  auto text = test::read(card);
  test::write(card, base::replace_all(text, "multiply samples by gain", "scale samples by a gain factor"));
  auto st = update(*idx);
  CHECK(st.changed);
  auto v = analysis::Views(*idx).view("dsp", 1);
  REQUIRE(v);
  CHECK(base::contains(*v, "scale samples by a gain factor"));
}

TEST_CASE("index: tickets, probes and runs are loaded from .karkas") {
  test::FixtureCopy p("wavkit");
  test::write(p / ".karkas/tickets/T-0001.ksl",
              "@ticket T-0001\nkind    bug\norigin  human\nstatus  descending\nsymptom crackle\n--- trail\n"
              "L0 orchestrator at=root pick=stream difficulty=M why=x\n");
  test::write(p / ".karkas/probes/run1.jsonl",
              "{\"link\":\"stream.pump->stream.ring\",\"metric\":\"fill\",\"v\":0}\n"
              "{\"link\":\"stream.pump->stream.ring\",\"metric\":\"fill\",\"v\":8192}\n"
              "{\"link\":\"stream.pump->stream.ring\",\"metric\":\"fill\",\"v\":3238}\n");
  test::write(p / ".karkas/runs/20261107-worker-stream.ring.jsonl",
              "{\"type\":\"step\",\"n\":1}\n{\"type\":\"run_end\",\"ticket\":\"T-0001\",\"role\":\"worker\","
              "\"block\":\"stream.ring\",\"provider\":\"anthropic\",\"model\":\"m\",\"tier\":\"cheap\",\"attempt\":1,"
              "\"input_tokens\":100,\"output_tokens\":20,\"cache_write_tokens\":0,\"cache_read_tokens\":50,"
              "\"cost_usd\":0.01,\"duration_ms\":900,\"steps\":3,\"outcome\":\"fixed\",\"ts\":1730000000}\n");
  auto idx = open_index(p.path());
  update(*idx);
  auto snap = idx->snapshot();
  REQUIRE(snap.tickets.size() == 1);
  CHECK(snap.tickets[0].status == "descending");
  CHECK(snap.tickets[0].current_block == "stream");
  CHECK(snap.tickets[0].title == "crackle");
  REQUIRE(snap.probes.size() == 1);
  CHECK(snap.probes[0].str() == "stream.pump->stream.ring fill min=0 avg=3810 max=8192 anomaly=min0");
  CHECK(snap.probes[0].link_id > 0);
  auto runs = idx->runs();
  REQUIRE(runs.size() == 1);
  CHECK(runs[0].cache_read_tokens == 50);
  CHECK(runs[0].outcome == "fixed");
  // Rebuilding from scratch keeps the runs (they come from journals).
  idx.reset();
  fs::remove(p / ".karkas/index.db");
  auto idx2 = open_index(p.path());
  update(*idx2);
  CHECK(idx2->runs().size() == 1);
  CHECK(base::contains(analysis::Views(*idx2).probes("stream"), "anomaly=min0"));
}

TEST_CASE("index: schema queries (7.3)") {
  test::FixtureCopy p("wavkit");
  auto idx = open_index(p.path());
  update(*idx);
  auto deps = analysis::Views(*idx).dependent_blocks("stream.ring");
  CHECK(deps == std::vector<std::string>{"dsp.chain"});
  CHECK(analysis::Views(*idx).dependent_blocks("dsp.gain") == std::vector<std::string>{"dsp.chain"});
  auto shared = analysis::Views(*idx).dependent_blocks("shared.types");
  CHECK(shared.size() == 11);

  auto path = analysis::Views(*idx).path("io.reader", "mix");
  REQUIRE(path);
  CHECK(base::contains(*path, "path io.reader -> mix hops=4"));
  CHECK(base::contains(*path, "stream.ring:pop"));
  CHECK(base::contains(*path, "dsp.chain:in"));

  auto w = analysis::Views(*idx).writers("stream.ring:push");
  REQUIRE(w);
  CHECK(base::contains(*w, "stream.pump:frames"));
  auto r = analysis::Views(*idx).readers("stream.ring:pop");
  REQUIRE(r);
  CHECK(base::contains(*r, "dsp.chain:in"));
  CHECK(base::contains(analysis::Views(*idx).by_thread("reader"), "stream.pump"));
  CHECK(base::contains(analysis::Views(*idx).search("wraparound"), "stream.ring"));
  CHECK(base::contains(analysis::Views(*idx).search("lock-free ring"), "stream.ring"));
  CHECK(analysis::Views(*idx).search("nothing-like-this") == "(no matches)\n");
  auto h = analysis::Views(*idx).history("stream.ring");
  REQUIRE(h);
  CHECK(*h == "hist T-0042 drop at wraparound -> mask index with cap-1\n");
  auto n = analysis::Views(*idx).neighbors("stream", "", "out");
  REQUIRE(n);
  CHECK(base::contains(*n, "out  stream.ring:pop  -data->  dsp.chain:in"));
  CHECK_FALSE(base::contains(*n, "io.reader"));
  auto bad = analysis::Views(*idx).view("nope", 1);
  CHECK_FALSE(bad);
  CHECK(analysis::Views(*idx).drift() == "(no drift)\n");
}

TEST_CASE("index: schema errors are stored in the drift table and mark blocks") {
  test::FixtureCopy p("wavkit");
  auto card = p / "blocks/dsp/chain/block.ksl";
  test::write(card, base::replace_all(test::read(card), "call    dsp.echo:process", "call    dsp.echo:missing"));
  auto idx = open_index(p.path());
  update(*idx);
  auto snap = idx->snapshot();
  CHECK(snap.block("dsp.chain")->status == "drift");
  CHECK(snap.block("dsp")->status == "drift");
  CHECK(base::contains(analysis::Views(*idx).drift("dsp"), "drift E E03 dsp.chain blocks/dsp/chain/block.ksl:10 block 'dsp.echo' has no port 'missing'"));
}

TEST_CASE("views: who reads the data of a block without a link depends on it (bugs.txt 37)") {
  test::TempDir d("handed");
  test::write(d / "project.ksl", "@project cafe\nlang    javascript html css\n");
  const auto card = [&](const std::string& id, const std::string& lines) {
    test::write(d / ("blocks/" + base::replace_all(id, ".", "/") + "/block.ksl"), "@block " + id + "\npurpose p\n" + lines);
  };
  const std::string leaf = "kind    leaf\nthread  main\n";
  card("app", "kind    entry\nthread  main\ncall    rules.shift:create\ncall    ui.hud:render\ncall    view.scene:draw\ncall    view.floor:draw\n");
  card("rules", "kind    group\n");
  card("ui", "kind    group\n");
  card("view", "kind    group\n");
  card("rules.shift", leaf + "fn      create(plan) -> Shift\nfn      name(shift) -> text\ninv     i\n");
  card("rules.guide", leaf + "fn      advise(shift) -> text\ninv     i\n");
  card("ui.hud", leaf + "fn      render(root, shift) -> void\ninv     i\n");
  // A part of its parameter: the note says what is in it.
  card("view.scene", leaf + "fn      draw(ctx, model) -> void\ninv     i\nnote    model: { owner, shift, cats: { shift } }, time: { hour }\n");
  card("view.floor", leaf + "fn      draw(ctx, model) -> void\ninv     i\nnote    model: { owner, cats: { shift } }, shifted: { shift }\n");
  auto idx = analysis::Index::open(d.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  analysis::Views views(**idx);
  const auto who = views.dependents("rules.shift");
  REQUIRE(who);
  CHECK_MESSAGE(base::contains(*who, "app          call    app -> rules.shift:create"), *who);
  CHECK_MESSAGE(base::contains(*who, "ui.hud       handed  rules.shift:create -> ui.hud:render(shift)"), *who);
  CHECK_MESSAGE(base::contains(*who, "view.scene   handed  rules.shift:create -> view.scene:draw(model.shift)"), *who);
  CHECK_MESSAGE(base::contains(*who, "rules.guide  handed  rules.shift:create -> rules.guide:advise(shift)"), *who);
  CHECK_MESSAGE(!base::contains(*who, "view.floor"), *who);  // what lies deeper is not its parameter
  using Blocks = std::vector<std::string>;
  CHECK((views.dependent_blocks("rules.shift") == Blocks{"app", "rules.guide", "ui.hud", "view.scene"}));
  // Of the group only who stands outside.
  CHECK((views.dependent_blocks("rules") == Blocks{"app", "ui.hud", "view.scene"}));
  const auto of_group = views.dependents("rules");
  REQUIRE(of_group);
  CHECK_MESSAGE(!base::contains(*of_group, "rules.guide:advise"), *of_group);
  // Seen from both ends, and one way when one is asked for.
  CHECK(base::contains(views.view("ui.hud", 2).value_or(""), "rules.shift:create -> ui.hud:render(shift)"));
  CHECK(base::contains(views.view("rules.shift", 2).value_or(""), "rules.shift:create -> view.scene:draw(model.shift)"));
  CHECK(base::contains(views.neighbors("ui.hud", "", "in").value_or(""), "-handed->"));
  CHECK_FALSE(base::contains(views.neighbors("ui.hud", "", "out").value_or(""), "-handed->"));
  CHECK_FALSE(base::contains(views.neighbors("ui.hud", "call", "both").value_or(""), "-handed->"));
  CHECK((views.dependent_blocks("ui.hud") == Blocks{"app"}));
}

TEST_CASE("views: a block of the library is handed what it works with, its line origin says so (ADR 0123)") {
  test::TempDir d("takes");
  test::write(d / "project.ksl", "@project cafe\nlang    cpp\n");
  const auto card = [&](const std::string& id, const std::string& lines) { test::write(d / ("blocks/" + id + "/block.ksl"), "@block " + id + "\npurpose p\nkind    leaf\nthread  main\n" + lines); };
  card("sessions", "origin  shop:sessions@1\nfn      open(user) -> token\ninv     i\n");
  card("login", "origin  shop:login@1 takes=sessions,gone\nfn      sign_in(name) -> answer\ninv     i\n");
  auto idx = analysis::Index::open(d.path());
  REQUIRE(idx);
  REQUIRE((*idx)->update());
  analysis::Views views(**idx);
  const auto who = views.dependents("sessions");
  REQUIRE(who);
  CHECK_MESSAGE(base::contains(*who, "login  handed  sessions -> login"), *who);
  CHECK((views.dependent_blocks("sessions") == std::vector<std::string>{"login"}));
  CHECK(base::contains(views.view("login", 2).value_or(""), "handed  sessions -> login"));
  CHECK_FALSE(base::contains(views.view("login", 2).value_or(""), "gone -> login"));
}
