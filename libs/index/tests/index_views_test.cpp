#include <doctest/doctest.h>

#include <filesystem>
#include <string>
#include <vector>

#include "kk/core/text.hpp"
#include "kk/index/hash.hpp"
#include "kk/index/code_files.hpp"
#include "kk/index/index.hpp"
#include "kk/index/views.hpp"
#include "kk/test/support.hpp"
#include "kk/test/indexed.hpp"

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
  auto overview = index::Views(*idx).overview();
  idx.reset();
  fs::remove(p / ".karkas/index.db");
  auto idx2 = open_index(p.path());
  CHECK(update(*idx2).changed);
  CHECK(index::Views(*idx2).overview() == overview);
  CHECK(fs::exists(p / ".karkas/.gitignore"));
}

TEST_CASE("index: a card change is picked up by the incremental update") {
  test::FixtureCopy p("wavkit");
  auto idx = open_index(p.path());
  update(*idx);
  auto card = p / "blocks/dsp/gain/block.ksl";
  auto text = test::read(card);
  test::write(card, core::replace_all(text, "multiply samples by gain", "scale samples by a gain factor"));
  auto st = update(*idx);
  CHECK(st.changed);
  auto v = index::Views(*idx).view("dsp", 1);
  REQUIRE(v);
  CHECK(core::contains(*v, "scale samples by a gain factor"));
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
  CHECK(core::contains(index::Views(*idx2).probes("stream"), "anomaly=min0"));
}

TEST_CASE("index: schema queries (7.3)") {
  test::FixtureCopy p("wavkit");
  auto idx = open_index(p.path());
  update(*idx);
  auto deps = index::Views(*idx).dependent_blocks("stream.ring");
  CHECK(deps == std::vector<std::string>{"dsp.chain"});
  CHECK(index::Views(*idx).dependent_blocks("dsp.gain") == std::vector<std::string>{"dsp.chain"});
  auto shared = index::Views(*idx).dependent_blocks("shared.types");
  CHECK(shared.size() == 11);

  auto path = index::Views(*idx).path("io.reader", "mix");
  REQUIRE(path);
  CHECK(core::contains(*path, "path io.reader -> mix hops=4"));
  CHECK(core::contains(*path, "stream.ring:pop"));
  CHECK(core::contains(*path, "dsp.chain:in"));

  auto w = index::Views(*idx).writers("stream.ring:push");
  REQUIRE(w);
  CHECK(core::contains(*w, "stream.pump:frames"));
  auto r = index::Views(*idx).readers("stream.ring:pop");
  REQUIRE(r);
  CHECK(core::contains(*r, "dsp.chain:in"));
  CHECK(core::contains(index::Views(*idx).by_thread("reader"), "stream.pump"));
  CHECK(core::contains(index::Views(*idx).search("wraparound"), "stream.ring"));
  CHECK(core::contains(index::Views(*idx).search("lock-free ring"), "stream.ring"));
  CHECK(index::Views(*idx).search("nothing-like-this") == "(no matches)\n");
  auto h = index::Views(*idx).history("stream.ring");
  REQUIRE(h);
  CHECK(*h == "hist T-0042 drop at wraparound -> mask index with cap-1\n");
  auto n = index::Views(*idx).neighbors("stream", "", "out");
  REQUIRE(n);
  CHECK(core::contains(*n, "out  stream.ring:pop  -data->  dsp.chain:in"));
  CHECK_FALSE(core::contains(*n, "io.reader"));
  auto bad = index::Views(*idx).view("nope", 1);
  CHECK_FALSE(bad);
  CHECK(index::Views(*idx).drift() == "(no drift)\n");
}

TEST_CASE("index: schema errors are stored in the drift table and mark blocks") {
  test::FixtureCopy p("wavkit");
  auto card = p / "blocks/dsp/chain/block.ksl";
  test::write(card, core::replace_all(test::read(card), "call    dsp.echo:process", "call    dsp.echo:missing"));
  auto idx = open_index(p.path());
  update(*idx);
  auto snap = idx->snapshot();
  CHECK(snap.block("dsp.chain")->status == "drift");
  CHECK(snap.block("dsp")->status == "drift");
  CHECK(core::contains(index::Views(*idx).drift("dsp"), "drift E E03 dsp.chain blocks/dsp/chain/block.ksl:10 block 'dsp.echo' has no port 'missing'"));
}
