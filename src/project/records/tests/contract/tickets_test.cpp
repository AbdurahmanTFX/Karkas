#include <doctest/doctest.h>
#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <thread>
#include <atomic>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/ksl.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

project::TrailEntry level(int n, std::string role, std::vector<project::Attr> attrs) {
  project::TrailEntry e;
  e.type = project::TrailEntry::Type::Level;
  e.level = n;
  e.role = std::move(role);
  e.attrs = std::move(attrs);
  return e;
}

project::Ticket spec_ticket(project::TicketStore& store) {
  auto t = store.create(project::TicketKind::Bug, "tester", "crackle in output after ~10 s of playback, worse with echo enabled",
                        {"contract stream.ring/no_drop FAIL: dropped=37 of 480000 frames",
                         "probe stream.pump->stream.ring fill_min=0 at t=9.8s"});
  REQUIRE(t);
  REQUIRE(store.append(t->id, level(0, "orchestrator",
                                    {{"at", "root"}, {"suspect", "stream,dsp"}, {"pick", "stream"}, {"difficulty", "M"},
                                     {"why", "frames dropped before dsp; ring runs empty"}})));
  REQUIRE(store.append(t->id, level(1, "navigator",
                                    {{"at", "stream"}, {"suspect", "stream.ring,stream.pump"}, {"ruled_out", "stream.pump"},
                                     {"pick", "stream.ring"}, {"why", "pump rate ok 48k/s; drops at wraparound"}})));
  auto loaded = store.load(t->id);
  REQUIRE(loaded);
  return *loaded;
}

}  // namespace

TEST_CASE("tickets: create assigns sequential ids and writes canonical KSL") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto a = store.create(project::TicketKind::Bug, "human", "sound crackles", {"fact one"});
  auto b = store.create(project::TicketKind::Feature, "human", "add reverb", {});
  REQUIRE(a);
  REQUIRE(b);
  CHECK(a->id == "T-0001");
  CHECK(b->id == "T-0002");
  CHECK(kk::test::read(store.file("T-0001")) ==
        "@ticket T-0001\nkind    bug\norigin  human\nstatus  open\nsymptom sound crackles\nfact    fact one\n");
  CHECK(kk::test::read(store.file("T-0002")).find("task    add reverb") != std::string::npos);
}

TEST_CASE("tickets: path views of appendix D") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto t = spec_ticket(store);
  const std::string base =
      "kind    bug\n"
      "symptom crackle in output after ~10 s of playback, worse with echo enabled\n"
      "fact    contract stream.ring/no_drop FAIL: dropped=37 of 480000 frames\n"
      "fact    probe stream.pump->stream.ring fill_min=0 at t=9.8s\n";
  auto before_l1 = t;  // the navigator's view is built before it writes its own entry
  before_l1.trail.pop_back();
  CHECK(project::path_view(before_l1, "stream") ==
        "@ticket " + t.id + " view=path at=stream\n" + base +
            "--- trail\n"
            "L0 orchestrator at=root pick=stream difficulty=M why=\"frames dropped before dsp; ring runs empty\"\n");
  CHECK(project::path_view(t, "stream.ring") ==
        "@ticket " + t.id + " view=path at=stream.ring\n" + base +
            "--- trail\n"
            "L0 orchestrator at=root pick=stream difficulty=M why=\"frames dropped before dsp; ring runs empty\"\n"
            "L1 navigator    at=stream ruled_out=stream.pump pick=stream.ring why=\"pump rate ok 48k/s; drops at wraparound\"\n");
  // A view for another branch does not see the stream navigator's entry.
  auto other = project::path_view(t, "dsp.chain");
  CHECK_FALSE(base::contains(other, "L1 navigator"));
  CHECK(base::estimate_tokens(project::path_view(t, "stream.ring")) <= 600);
}

TEST_CASE("tickets: path view keeps only the latest decision of a level") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto t = spec_ticket(store);
  REQUIRE(store.append(t.id, level(2, "worker", {{"at", "stream.ring"}, {"model", "cheap"}, {"attempt", "1"}, {"outcome", "not_here"}})));
  REQUIRE(store.append(t.id, level(1, "navigator", {{"at", "stream"}, {"ruled_out", "stream.ring"}, {"pick", "stream.pump"}, {"why", "ring ok"}})));
  auto loaded = store.load(t.id);
  REQUIRE(loaded);
  auto v = project::path_view(*loaded, "stream.pump");
  CHECK(base::contains(v, "pick=stream.pump"));
  CHECK_FALSE(base::contains(v, "pick=stream.ring"));
  CHECK_FALSE(base::contains(v, "outcome=not_here"));
}

TEST_CASE("tickets: new facts fold under the budget, original facts stay") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto t = spec_ticket(store);
  // Repeated attempts fold into one trail line (repeats=N), so it takes many observations to
  // reach the budget.
  for (int i = 0; i < 30; ++i) {
    REQUIRE(store.append(t.id, level(2, "worker", {{"at", "stream.ring"}, {"attempt", std::to_string(i + 1)}}),
                         std::vector<std::string>{fmt::format("observed value {} at step {} with a fairly long explanation of the probe", i, i)}));
  }
  auto loaded = store.load(t.id);
  REQUIRE(loaded);
  auto v = project::path_view(*loaded, "stream.ring", 600);
  CHECK(base::estimate_tokens(v) <= 600);
  CHECK(base::contains(v, "facts in ticket file"));
  CHECK(base::contains(v, "fact    contract stream.ring/no_drop FAIL"));
  CHECK(base::contains(v, "observed value 29"));  // the latest new fact is kept
  CHECK_FALSE(base::contains(v, "observed value 0 "));
  CHECK(base::contains(v, "repeats=30"));
}

TEST_CASE("tickets: the root view tells the orchestrator how its earlier descents ended") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto t = store.create(project::TicketKind::Feature, "human", "add a slow pickup", {});
  REQUIRE(t);
  // Three runs: each dispatched to the same leaf, which asked for a contract change.
  for (int run = 0; run < 3; ++run) {
    REQUIRE(store.append(t->id, level(0, "orchestrator",
                                      {{"at", "root"}, {"suspect", "dsp.echo,stream.ring"}, {"pick", "dsp.echo"},
                                       {"difficulty", "S"}, {"why", fmt::format("try {}", run)}}),
                         std::vector<std::string>{"status dsp.echo drift D04"}));
    REQUIRE(store.append(t->id, level(2, "worker", {{"at", "dsp.echo"}, {"model", "cheap"}, {"attempt", "1"},
                                                    {"outcome", "needs_contract_change"}})));
    REQUIRE(store.add_result(t->id, {{"status", "needs_contract_change", {}, 0},
                                     {"cause", fmt::format("api/echo.hpp lacks set_mix (run {})", run), {}, 0},
                                     {"cost", "in=1 out=1", {}, 0}}));
  }
  auto loaded = store.load(t->id);
  REQUIRE(loaded);
  auto v = project::path_view(*loaded, "root");
  // The own decision is shown once, with its suspects and the number of repeats.
  CHECK(base::contains(v, "suspect=dsp.echo,stream.ring pick=dsp.echo"));
  CHECK(base::contains(v, "repeats=3"));
  CHECK(base::contains(v, "why=\"try 2\""));
  CHECK_FALSE(base::contains(v, "why=\"try 0\""));
  // A repeated observation appears once.
  CHECK(v.find("status dsp.echo drift D04") == v.rfind("status dsp.echo drift D04"));
  // How the descents ended, folded.
  CHECK(base::contains(v, "--- earlier descents from here (oldest first)"));
  CHECK(base::contains(v, "tried   dsp.echo -> worker at dsp.echo: needs_contract_change (x3)"));
  // The latest result, without its cost line.
  CHECK(base::contains(v, "--- last result\nstatus  needs_contract_change\ncause   api/echo.hpp lacks set_mix (run 2)\n"));
  CHECK_FALSE(base::contains(v, "in=1 out=1"));
  // The leaf where the descents ended sees the latest result too; another branch does not.
  auto leaf = project::path_view(*loaded, "dsp.echo");
  CHECK(base::contains(leaf, "cause   api/echo.hpp lacks set_mix (run 2)"));
  CHECK(base::contains(leaf, "outcome=needs_contract_change repeats=3"));
  CHECK_FALSE(base::contains(leaf, "--- earlier descents"));
  CHECK_FALSE(base::contains(project::path_view(*loaded, "stream.ring"), "lacks set_mix"));
}

TEST_CASE("tickets: two proposed changes stay two lines of the path view, not one with repeats=2") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto t = store.create(project::TicketKind::Feature, "human", "breathing columns", {});
  REQUIRE(t);
  for (const char* c : {"C-0006", "C-0007"}) {
    REQUIRE(store.append(t->id, level(0, "orchestrator", {{"at", "root"}, {"outcome", "change"}, {"why", std::string("proposed ") + c}})));
  }
  auto loaded = store.load(t->id);
  REQUIRE(loaded);
  auto v = project::path_view(*loaded, "root");
  CHECK(base::contains(v, "why=\"proposed C-0006\""));
  CHECK(base::contains(v, "why=\"proposed C-0007\""));
  CHECK_FALSE(base::contains(v, "repeats=2"));
}

TEST_CASE("tickets: below the root the last result of a feature shows only the lines of that block") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto t = store.create(project::TicketKind::Feature, "human", "pace", {});
  REQUIRE(t);
  REQUIRE(store.append(t->id, level(0, "orchestrator", {{"at", "root"}, {"pick", "view.hud"}})));
  REQUIRE(store.append(t->id, level(2, "worker", {{"at", "view.hud"}, {"outcome", "needs_contract_change"}})));
  REQUIRE(store.add_result(t->id, {{"status", "done", {}, 0},
                                   {"fix", "config: constants added", {}, 0},
                                   {"files", "config: api/config.hpp", {}, 0},
                                   {"fix", "view.hud: shows the pace", {}, 0}}));
  auto loaded = store.load(t->id);
  REQUIRE(loaded);
  auto hud = project::path_view(*loaded, "view.hud");
  CHECK(base::contains(hud, "fix     view.hud: shows the pace"));
  CHECK_FALSE(base::contains(hud, "config: constants added"));
  CHECK(base::contains(project::path_view(*loaded, "root"), "config: constants added"));
}

TEST_CASE("tickets: append-only is enforced") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto t = spec_ticket(store);
  auto changed = t;
  changed.symptom.value = "something else";
  CHECK_FALSE(store.save(changed));
  auto dropped = t;
  dropped.trail.pop_back();
  CHECK_FALSE(store.save(dropped));
  auto rewritten = t;
  rewritten.facts[0].text = "edited";
  CHECK_FALSE(store.save(rewritten));
  REQUIRE(store.set_status(t.id, project::TicketStatus::Fixing));
  CHECK(store.load(t.id)->status.value == "fixing");
  REQUIRE(store.append_line(t.id, "answer  at=stream.pump \"rate is 48k/s\""));
  CHECK(store.load(t.id)->trail.back().text == "rate is 48k/s");
  CHECK_FALSE(store.append_line(t.id, "@block nope"));
  CHECK_FALSE(store.append(t.id, level(2, "worker", {{"at", "x"}}), {"a", "b", "c"}));
}

TEST_CASE("tickets: one agent per ticket (lock file)") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto t = spec_ticket(store);
  {
    auto l1 = store.lock(t.id, "worker stream.ring");
    REQUIRE(l1);
    auto l2 = store.lock(t.id, "navigator");
    CHECK_FALSE(l2);
  }
  auto l3 = store.lock(t.id, "again");
  CHECK(l3);
}

TEST_CASE("tickets: a human edits the whole ticket, the id stays, a locked ticket is refused (ADR 0033)") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  auto t = spec_ticket(store);
  auto text = kk::test::read(store.file(t.id));
  // The symptom and an original fact are changed, a fact added: refused for agents, allowed here.
  auto edited = base::replace_all(text, "worse with echo enabled", "only with echo enabled");
  edited = base::replace_all(edited, "fact    probe stream.pump->stream.ring fill_min=0 at t=9.8s\n",
                       "fact    probe stream.pump->stream.ring fill_min=0 at t=9.8s\nfact    happens on 44.1 kHz files too\n");
  project::Ticket changed = t;
  changed.symptom.value = "only with echo";
  CHECK_FALSE(store.save(changed));  // the agents' path stays append-only
  auto r = store.edit_by_human(t.id, edited);
  REQUIRE(r);
  CHECK(r->symptom.value.find("only with echo enabled") != std::string::npos);
  CHECK(r->facts.size() == 3);
  CHECK(r->trail.size() == 2);
  CHECK_FALSE(std::filesystem::exists(d.path() / ".karkas" / "tickets" / (t.id + ".lock")));
  // Broken text, another id, an unknown status: nothing written.
  auto before = kk::test::read(store.file(t.id));
  CHECK_FALSE(store.edit_by_human(t.id, "@ticket T-0001\nkind bug\nstatus  open\n  bad indent\n"));
  auto other = store.edit_by_human(t.id, base::replace_all(before, "@ticket T-0001", "@ticket T-0099"));
  REQUIRE_FALSE(other);
  CHECK(other.error().message.find("cannot change") != std::string::npos);
  CHECK_FALSE(store.edit_by_human(t.id, base::replace_all(before, "status  open", "status  sleeping")));
  CHECK(kk::test::read(store.file(t.id)) == before);
  // An agent holds the ticket: refused.
  auto lock = store.lock(t.id, "karkas run_ticket");
  REQUIRE(lock);
  auto busy = store.edit_by_human(t.id, before);
  REQUIRE_FALSE(busy);
  CHECK(busy.error().message.find("being worked on") != std::string::npos);
  CHECK_FALSE(store.edit_by_human("T-0042", before));
}

// --- known failures (ADR 0050) -------------------------------------------------------------

TEST_CASE("tickets: a path names the deepest block, not an id inside the path") {
  auto s = project::load_schema(kk::test::fixture("wavkit"));
  REQUIRE(s);
  CHECK(project::block_named_in("blocks/dsp/echo/impl/echo.cpp:24", *s) == "dsp.echo");
  CHECK(project::block_named_in("io.writer, blocks/io/writer/impl (WavWriter::write)", *s) == "io.writer");
  CHECK(project::block_named_in("Ring buffer corrupts frames in stream.ring at wraparound", *s) == "stream.ring");
  CHECK(project::block_named_in("contract stream.ring/no_drop FAIL", *s) == "stream.ring");
  CHECK(project::block_named_in("the output sounds wrong", *s).empty());
}

TEST_CASE("tickets: open bugs by block leave out closed tickets and other kinds") {
  kk::test::TempDir d{"tk"};
  auto s = project::load_schema(kk::test::fixture("wavkit"));
  REQUIRE(s);
  project::TicketStore store(d.path());
  REQUIRE(store.create(project::TicketKind::Bug, "agent", "bytes swapped", {"found at blocks/io/writer/impl/writer.cpp:40"}));
  REQUIRE(store.create(project::TicketKind::Bug, "agent", "ring drops frames", {"block stream.ring"}));
  REQUIRE(store.create(project::TicketKind::Feature, "human", "add reverb to dsp.chain", {"block dsp.chain"}));
  REQUIRE(store.create(project::TicketKind::Change, "human", "rename the gain port", {"block dsp.gain"}));
  auto closed = store.create(project::TicketKind::Bug, "agent", "mix not clipped", {"found at mix"});
  REQUIRE(closed);
  closed->status.value = "closed";
  REQUIRE(store.save(*closed));
  auto bugs = project::open_bugs(store, *s);
  REQUIRE(bugs);
  CHECK(bugs->size() == 2);
  REQUIRE(bugs->contains("io.writer"));
  CHECK(bugs->at("io.writer")[0].symptom.value == "bytes swapped");
  CHECK(bugs->contains("stream.ring"));
  CHECK_FALSE(bugs->contains("mix"));
  CHECK_FALSE(bugs->contains("dsp.chain"));
  CHECK_FALSE(bugs->contains("dsp.gain"));
}

TEST_CASE("tickets: known failures name their tickets and the rest stay unexplained") {
  kk::test::TempDir d{"tk"};
  auto s = project::load_schema(kk::test::fixture("wavkit"));
  REQUIRE(s);
  project::TicketStore store(d.path());
  REQUIRE(store.create(project::TicketKind::Bug, "agent", "bytes swapped", {"block io.writer"}));
  REQUIRE(store.create(project::TicketKind::Bug, "agent", "gain applied twice", {"block dsp.chain"}));
  auto bugs = project::open_bugs(store, *s);
  REQUIRE(bugs);
  auto text = project::known_failures_text({"io.writer", "dsp", "dsp.echo"}, *bugs, *s);
  CHECK(text.find("--- known: these failures already have an open ticket\n") != std::string::npos);
  CHECK(text.find("io.writer  T-0001  bytes swapped\n") != std::string::npos);
  CHECK(text.find("dsp  T-0002  gain applied twice\n") != std::string::npos);  // a group: the tickets under it
  CHECK(text.find("--- no ticket: investigate them only if they are your task\ndsp.echo\n") != std::string::npos);
  CHECK(text.find("If one of the known failures is the bug of your task, fix it; otherwise leave it.") != std::string::npos);
  CHECK(text.ends_with("Any of them that started failing after your change is yours to fix.\n"));
  CHECK(project::known_failures_text({}, *bugs, *s).empty());
  CHECK(project::known_failures_text({"dsp.echo"}, {}, *s) ==
        "--- no ticket: investigate them only if they are your task\ndsp.echo\n"
        "Any of them that started failing after your change is yours to fix.\n");
}

TEST_CASE("tickets: other facts name the block when nothing before them does") {
  kk::test::TempDir d{"tk"};
  auto s = project::load_schema(kk::test::fixture("wavkit"));
  REQUIRE(s);
  project::TicketStore store(d.path());
  auto t = store.create(project::TicketKind::Bug, "human", "crackle after 10 s", {"contract stream.ring/no_drop FAIL"});
  REQUIRE(t);
  CHECK(project::ticket_block(*t, *s) == "stream.ring");
}

TEST_CASE("tickets: an absolute or ./ path names its block") {
  auto s = project::load_schema(kk::test::fixture("wavkit"));
  REQUIRE(s);
  CHECK(project::block_named_in("/home/u/work/wavkit/blocks/io/writer/impl/writer.cpp:40", *s) == "io.writer");
  CHECK(project::block_named_in("./blocks/dsp/echo/impl/echo.cpp", *s) == "dsp.echo");
}

TEST_CASE("tickets: a file listed by an imported block names that block") {
  auto s = project::load_schema(kk::test::fixture("wavkit"));
  REQUIRE(s);
  auto it = std::find_if(s->blocks.begin(), s->blocks.end(), [](const project::Block& b) { return b.id == "io.writer"; });
  REQUIRE(it != s->blocks.end());
  it->files.push_back(project::FilesDecl{{"src/wav/writer.cpp", "include/wav/writer.hpp"}});
  CHECK(project::block_named_in("src/wav/writer.cpp:40", *s) == "io.writer");
  CHECK(project::block_named_in("/home/u/proj/include/wav/writer.hpp", *s) == "io.writer");
}

TEST_CASE("tickets: needs and parent are written back, links refuse cycles, the graph orders the work (ADR 0063)") {
  kk::test::FixtureCopy p{"wavkit"};
  project::TicketStore store(p.path());
  auto a = store.create(project::TicketKind::Feature, "human", "add a limiter", {}, "dsp");
  auto b = store.create(project::TicketKind::Feature, "human", "use the limiter in the chain", {}, "dsp.chain");
  auto c = store.create(project::TicketKind::Feature, "human", "read flac files", {}, "io");
  auto d = store.create(project::TicketKind::Feature, "human", "document the limiter", {});
  REQUIRE((a && b && c && d));
  REQUIRE(store.set_links(b->id, {a->id}, ""));
  REQUIRE(store.set_links(d->id, {b->id}, a->id));
  auto text = kk::base::read_file(store.file(d->id));
  REQUIRE(text);
  CHECK(base::contains(*text, "parent  " + a->id));
  CHECK(base::contains(*text, "needs   " + b->id));
  auto back = store.load(d->id);
  REQUIRE(back);
  REQUIRE(back->needs.size() == 1);
  CHECK(back->parent.value == a->id);
  CHECK_FALSE(store.set_links(a->id, {d->id}, ""));  // a -> d -> b -> a
  CHECK_FALSE(store.set_links(a->id, {"T-0999"}, ""));

  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  auto all = store.list();
  REQUIRE(all);
  auto g = project::ticket_graph(*all, &*schema);
  CHECK(g.ready == std::vector<std::string>{a->id, c->id});
  CHECK(g.batches.size() == 1);  // dsp and io share no block: one batch
  REQUIRE(g.waiting.size() == 2);
  CHECK(g.critical == std::vector<std::string>{a->id, b->id, d->id});
  CHECK(base::contains(project::ticket_graph_text(g), b->id + " waits for " + a->id));
  CHECK(project::open_needs(*store.load(b->id), store) == std::vector<std::string>{a->id});
  REQUIRE(store.set_status(a->id, project::TicketStatus::Closed));
  CHECK(project::open_needs(*store.load(b->id), store).empty());
  auto all2 = store.list();
  auto g2 = project::ticket_graph(*all2, &*schema);
  CHECK(std::find(g2.ready.begin(), g2.ready.end(), b->id) != g2.ready.end());
}

TEST_CASE("tickets: ready tickets run side by side, a ticket whose needs close runs after (ADR 0063)") {
  kk::test::FixtureCopy p{"wavkit"};
  project::TicketStore store(p.path());
  auto a = store.create(project::TicketKind::Feature, "human", "limiter in dsp", {}, "dsp");
  auto b = store.create(project::TicketKind::Feature, "human", "flac in io", {}, "io");
  auto c = store.create(project::TicketKind::Feature, "human", "use the limiter", {}, "dsp.chain");
  REQUIRE((a && b && c));
  REQUIRE(store.set_links(c->id, {a->id}, ""));
  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  std::atomic<int> running{0};
  std::atomic<int> most{0};
  std::mutex mu;
  std::vector<std::string> order;
  auto runs = project::run_ready_tickets(p.path(), &*schema, 4, [&](const std::string& id) {
    const int now = ++running;
    int m = most.load();
    while (now > m && !most.compare_exchange_weak(m, now)) {
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    {
      std::lock_guard lk(mu);
      order.push_back(id);
    }
    REQUIRE(store.set_status(id, project::TicketStatus::Closed));
    --running;
  });
  CHECK(most.load() == 2);      // a and b together: they share no block
  REQUIRE(order.size() == 3);
  CHECK(order.back() == c->id);  // c waited for a
  CHECK(runs.size() == 3);
  for (const auto& r : runs) CHECK(r.status == "closed");
}

TEST_CASE("tickets: a scope of several blocks and the named agent (ADR 0072)") {
  kk::test::FixtureCopy p{"wavkit"};
  auto s = project::load_schema(p.path());
  REQUIRE(s);
  // Each block once, none inside another selected one.
  CHECK(project::checked_scope(" stream.ring,dsp , dsp.gain,stream.ring", *s).value() == "stream.ring, dsp");
  CHECK(project::checked_scope("root", *s).value().empty());
  CHECK(project::checked_scope("", *s).value().empty());
  REQUIRE_FALSE(project::checked_scope("dsp, nowhere", *s));
  CHECK(project::checked_scope("dsp, nowhere", *s).error().message.find("nowhere") != std::string::npos);
  CHECK(project::in_scope({"dsp", "stream.ring"}, "dsp.gain"));
  CHECK_FALSE(project::in_scope({"dsp", "stream.ring"}, "stream"));
  CHECK(project::in_scope({}, "io"));

  project::TicketStore store(p.path());
  auto t = store.create(project::TicketKind::Feature, "human", "reset on stop", {}, "stream.ring, dsp", "tester");
  REQUIRE(t);
  auto back = store.load(t->id);
  REQUIRE(back);
  CHECK(project::scope_blocks(back->scope.value) == std::vector<std::string>{"stream.ring", "dsp"});
  CHECK(back->agent.value == "tester");
  REQUIRE(store.set_agent(t->id, ""));
  CHECK_FALSE(store.load(t->id)->agent.set);
  CHECK_FALSE(store.set_agent(t->id, "painter"));
  // Tickets that share a block of their scopes do not run together.
  auto a = store.create(project::TicketKind::Feature, "human", "louder", {}, "io, dsp.gain");
  auto b = store.create(project::TicketKind::Feature, "human", "mixes", {}, "mix, io.reader");
  auto c = store.create(project::TicketKind::Feature, "human", "pump", {}, "stream.pump");
  REQUIRE(a);
  REQUIRE(b);
  REQUIRE(c);
  auto g = project::ticket_graph(*store.list(), &*s);
  REQUIRE(g.batches.size() == 2);
  CHECK(g.batches[0] == std::vector<std::string>{t->id, b->id, c->id});
  CHECK(g.batches[1] == std::vector<std::string>{a->id});
}

TEST_CASE("tickets: only a scope the human set is a limit to the agents (bugs.txt 35)") {
  kk::test::TempDir d{"tk"};
  project::TicketStore store(d.path());
  const auto view = [&](const char* origin) {
    const auto t = store.create(project::TicketKind::Feature, origin, "the ring can be reset", {}, "stream.ring");
    REQUIRE(t);
    const auto again = store.load(t->id);  // who asked is in the file
    REQUIRE(again);
    return project::path_view(*again, "stream.ring");
  };
  CHECK(view("human").find("the human limited this ticket to the blocks of scope") != std::string::npos);
  const auto begins = view("assistant");
  CHECK(begins.find("scope   stream.ring") != std::string::npos);
  CHECK(begins.find("the work begins at the blocks of scope") != std::string::npos);
  CHECK(begins.find("limited") == std::string::npos);
}
