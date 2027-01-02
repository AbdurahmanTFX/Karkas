#include <doctest/doctest.h>

#include "kk/base/error.hpp"
#include "kk/project/model.hpp"

using namespace kk;

namespace {
project::Block block(std::string_view text) {
  auto b = project::parse_block_text(text, "b.ksl");
  if (!b) FAIL(b.error().str());
  return *b;
}
kk::Error block_error(std::string_view text) {
  auto b = project::parse_block_text(text, "blocks/x/block.ksl");
  REQUIRE_FALSE(b);
  return b.error();
}
}  // namespace

TEST_CASE("model: leaf card with all directives") {
  auto b = block(R"(@block stream.ring
purpose lock-free single-producer single-consumer ring of audio frames
kind    leaf
thread  any
est     M
in      push Frame[] from=stream.pump:frames link=data sync=lock_free rate=48k/s
out     pop Frame[]
fn      capacity() -> size_t
use     shared.types
inv     push and pop never block
hist    T-0042 drop at wraparound -> mask index with cap-1
)");
  CHECK(b.id == "stream.ring");
  CHECK(b.kind == project::BlockKind::Leaf);
  CHECK(b.thread.value == "any");
  CHECK(b.est.value == "M");
  REQUIRE(b.ports.size() == 3);
  const project::Port* push = b.port("push");
  REQUIRE(push != nullptr);
  CHECK(push->dir == project::PortDir::In);
  CHECK(push->type == "Frame[]");
  REQUIRE(push->from);
  CHECK(push->from->str() == "stream.pump:frames");
  CHECK(push->link == project::LinkKind::Data);
  CHECK(push->link_written);
  CHECK(push->sync == "lock_free");
  CHECK(push->rate == "48k/s");
  CHECK(b.port("capacity")->signature() == "capacity() -> size_t");
  REQUIRE(b.hist.size() == 1);
  CHECK(b.hist[0].ticket == "T-0042");
  CHECK(b.hist[0].text == "drop at wraparound -> mask index with cap-1");
}

TEST_CASE("model: in port defaults to link=data and accepts event") {
  auto b = block("@block a\nin x Ev from=b:y\nin z Ev from=b:w link=event via=queue\n");
  CHECK(b.ports[0].link == project::LinkKind::Data);
  CHECK_FALSE(b.ports[0].link_written);
  CHECK(b.ports[1].link == project::LinkKind::Event);
  CHECK(b.ports[1].via == "queue");
}

TEST_CASE("model: fn signatures") {
  auto b = block("@block a\nfn open(path, AudioFormat) -> Result<Unit>\nfn start()\nfn mix(std::map<K, V> m)\n");
  REQUIRE(b.ports.size() == 3);
  CHECK(b.ports[0].params == std::vector<std::string>{"path", "AudioFormat"});
  CHECK(b.ports[0].ret == "Result<Unit>");
  CHECK(b.ports[1].params.empty());
  CHECK(b.ports[1].ret.empty());
  CHECK(b.ports[1].signature() == "start()");
  CHECK(b.ports[2].params == std::vector<std::string>{"std::map<K, V> m"});
}

TEST_CASE("model: call, use and state") {
  auto b = block("@block a\ncall dsp.gain:process via=direct\nuse shared.types\nstate counter int with=b.c sync=mutex\n");
  REQUIRE(b.calls.size() == 1);
  CHECK(b.calls[0].target.block == "dsp.gain");
  CHECK(b.calls[0].target.port == "process");
  CHECK(b.calls[0].via == "direct");
  CHECK(b.uses[0].target == "shared.types");
  REQUIRE(b.states.size() == 1);
  CHECK(b.states[0].with == "b.c");
  CHECK(b.states[0].sync == "mutex");
}

TEST_CASE("model: unknown directive is S03 with file:line:col") {
  auto e = block_error("@block x\npurpose p\n  colour red\n");
  CHECK(e.str() == "blocks/x/block.ksl:3:3: error S03: unknown directive 'colour' in @block");
}

TEST_CASE("model: repeated single directive is S05") {
  auto e = block_error("@block x\npurpose a\npurpose b\n");
  CHECK(e.code == "S05");
  CHECK(e.loc.line == 3);
  CHECK(e.str() == "blocks/x/block.ksl:3:1: error S05: 'purpose' may appear at most 1 time in @block");
}

TEST_CASE("model: more than six notes is S05 (bugs.txt 42)") {
  std::string card = "@block x\n";
  for (int i = 1; i <= 6; ++i) card += "note    what number " + std::to_string(i) + " holds\n";
  CHECK(block(card).notes.size() == 6);
  CHECK(project::write_block(block(card)) == card);
  auto e = block_error(card + "note g\n");
  CHECK(e.code == "S05");
  CHECK(e.loc.line == 8);
}

TEST_CASE("model: a block says its language (ADR 0120)") {
  const std::string card = "@block art\npurpose draws the pictures\nkind    group\nlang    python\n";
  CHECK(block(card).lang.value == "python");
  CHECK(project::write_block(block(card)) == card);
  CHECK(block_error("@block art\nlang pyton\n").code == "S04");
  CHECK(block_error("@block art\nlang python\nlang rust\n").code == "S05");
}

TEST_CASE("model: invalid kind value is S04 at the value column") {
  auto e = block_error("@block x\nkind    module\n");
  CHECK(e.str() == "blocks/x/block.ksl:2:9: error S04: 'kind' must be one of group|leaf|entry|shared, got 'module'");
}

TEST_CASE("model: invalid est is S04") {
  auto e = block_error("@block x\nest XL\n");
  CHECK(e.code == "S04");
  CHECK(e.loc.col == 5);
}

TEST_CASE("model: a block taken from the shop says which node it was and of which version (ADR 0096)") {
  const std::string card = "@block data.cache\npurpose keeps what was computed\nkind    leaf\nthread  any\nest     S\norigin  shop:cache@2\nfn      get(key) -> string\n";
  const auto b = block(card);
  CHECK(b.origin.value == "shop:cache@2");
  REQUIRE(b.from_shop());
  CHECK(b.from_shop()->node == "cache");
  CHECK(b.from_shop()->version == 2);
  CHECK(project::write_block(b) == card);
  CHECK(block("@block a\norigin shop:rate_limiter\n").from_shop()->version == 0);  // the version is not settled yet
  CHECK_FALSE(block("@block a\norigin team:cache@2\n").from_shop());                // of another place
  CHECK_FALSE(block("@block a\n").from_shop());
  CHECK(b.from_shop()->lang.empty());  // the project's one
  const std::string script = "@block cart\norigin  shop:cache@2 lang=javascript\n";
  CHECK(block(script).from_shop()->lang == "javascript");
  CHECK(block(script).from_shop()->version == 2);
  CHECK(project::write_block(block(script)) == script);
  CHECK(block("@block a\norigin   shop:cache   lang=js\n").origin.value == "shop:cache lang=javascript");
  // What its code stands on (ADR 0103).
  CHECK(block(script).from_shop()->base.empty());
  const std::string kept = "@block cart\norigin  shop:cache@2 lang=python base=sqlite\n";
  CHECK(block(kept).from_shop()->lang == "python");
  CHECK(block(kept).from_shop()->base == "sqlite");
  CHECK(project::write_block(block(kept)) == kept);
  CHECK(block("@block a\norigin shop:cache base=sqlite\n").from_shop()->base == "sqlite");
  CHECK(block("@block a\norigin shop:cache base=sqlite lang=py\n").origin.value == "shop:cache lang=python base=sqlite");
  for (const char* wrong : {"cache", "shop:", "shop:Cache@1", "shop:cache@", "shop:cache@0", "shop:cache@x", "shop:cache@1 more", "shop:cache lang=klingon", "shop:cache lang=", "shop:cache by=me",
                            "shop:cache base=", "shop:cache base=SQLite", "shop:cache base=a base=b", "shop:cache lang=python lang=cpp",
                            "lang=python", "lang=python shop:cache", ""}) {
    CAPTURE(wrong);
    const auto e = block_error("@block a\norigin " + std::string(wrong) + "\n");
    CHECK(e.code == "S04");
    CHECK(e.loc.line == 2);
  }
}

TEST_CASE("model: bad from= reference is S04") {
  auto e = block_error("@block x\nin      a T from=nowhere\n");
  CHECK(e.str() == "blocks/x/block.ksl:2:13: error S04: from= expects <block>:<port>, got 'nowhere'");
}

TEST_CASE("model: link= accepts only data or event") {
  auto e = block_error("@block x\nin a T from=b:c link=call\n");
  CHECK(e.code == "S04");
  CHECK(e.loc.col == 17);
}

TEST_CASE("model: unknown attribute is S04") {
  auto e = block_error("@block x\nout a T speed=fast\n");
  CHECK(e.str() == "blocks/x/block.ksl:2:9: error S04: unknown attribute 'speed' for 'out'");
}

TEST_CASE("model: port needs a name and a type") {
  auto e = block_error("@block x\nin onlyname\n");
  CHECK(e.code == "S04");
  auto e2 = block_error("@block x\nin Bad T\n");
  CHECK(e2.code == "S04");
}

TEST_CASE("model: state needs with=") {
  auto e = block_error("@block x\nstate n int sync=mutex\n");
  CHECK(e.code == "S04");
  CHECK(e.message == "state needs with=<block>");
}

TEST_CASE("model: hist needs a ticket id") {
  auto e = block_error("@block x\nhist fixed something\n");
  CHECK(e.code == "S04");
  CHECK(e.loc.line == 2);
}

TEST_CASE("model: fn without parameter list is S04") {
  auto e = block_error("@block x\nfn capacity -> size_t\n");
  CHECK(e.code == "S04");
  CHECK(e.loc.col == 13);
}

TEST_CASE("model: sections are not allowed in a card") {
  auto e = block_error("@block x\npurpose p\n--- trail\n");
  CHECK(e.code == "S07");
  CHECK(e.loc.line == 3);
}

TEST_CASE("model: project with dirs and rules") {
  auto p = project::parse_project_text(
      "@project karkas\nidea    schema IDE\nlang    cpp\ndirs    blocks=. api=include impl=src\nrule    r1\nrule    r2\n",
      "project.ksl");
  REQUIRE(p);
  CHECK(p->name == "karkas");
  CHECK(p->dirs.blocks == ".");
  CHECK(p->dirs.api == "include");
  CHECK(p->dirs.impl == "src");
  CHECK(p->dirs.tests == "tests");
  CHECK(p->rules.size() == 2);
  CHECK(project::write_project(*p) == "@project karkas\nidea    schema IDE\nlang    cpp\ndirs    blocks=. api=include impl=src\nrule    r1\nrule    r2\n");
}

TEST_CASE("model: ticket with trail and result") {
  auto t = project::parse_ticket_text(R"(@ticket T-0042
kind    bug
origin  tester
status  open
symptom crackle in output after ~10 s of playback, worse with echo enabled
fact    contract stream.ring/no_drop FAIL: dropped=37 of 480000 frames
--- trail
L0 orchestrator at=root   suspect=stream,dsp pick=stream difficulty=M why="frames dropped before dsp; ring runs empty"
fact    probe ok
answer at=stream.pump "rate is 48k/s"
L2 worker       at=stream.ring model=cheap attempt=1 outcome=fixed
--- result
status  fixed
cost    in=21480 out=2930 cache_read=15210
)",
                             "T-0042.ksl");
  REQUIRE(t);
  CHECK(t->kind_enum() == project::TicketKind::Bug);
  CHECK(t->status_enum() == project::TicketStatus::Open);
  REQUIRE(t->facts.size() == 1);
  REQUIRE(t->trail.size() == 4);
  CHECK(t->trail[0].type == project::TrailEntry::Type::Level);
  CHECK(t->trail[0].level == 0);
  CHECK(t->trail[0].role == "orchestrator");
  CHECK(t->trail[0].list("suspect") == std::vector<std::string>{"stream", "dsp"});
  CHECK(t->trail[0].get("why") == "frames dropped before dsp; ring runs empty");
  CHECK(t->trail[1].type == project::TrailEntry::Type::Fact);
  CHECK(t->trail[2].type == project::TrailEntry::Type::Answer);
  CHECK(t->trail[2].get("at") == "stream.pump");
  CHECK(t->trail[2].text == "rate is 48k/s");
  CHECK(t->trail[3].get("outcome") == "fixed");
  CHECK(t->result_value("cost") == "in=21480 out=2930 cache_read=15210");
}

TEST_CASE("model: ticket rejects unknown section") {
  auto t = project::parse_ticket_text("@ticket T-0001\nkind bug\n--- notes\n", "t.ksl");
  REQUIRE_FALSE(t);
  CHECK(t.error().code == "S07");
}

TEST_CASE("model: report with a proposal diff") {
  auto r = project::parse_report_text(R"(@report T-0042 from=stream.ring role=worker
status  needs_contract_change
cause   push needs a timeout
files   impl/ring.cpp, tests/unit/ring_test.cpp
api     change_requested
--- diff
~ @block stream.ring
+ fn try_push(Frame[], int) -> bool
)",
                             "r.ksl");
  REQUIRE(r);
  CHECK(r->from == "stream.ring");
  CHECK(r->role == "worker");
  CHECK(r->status == "needs_contract_change");
  CHECK(r->files == "impl/ring.cpp, tests/unit/ring_test.cpp");
  REQUIRE(r->proposal.size() == 2);
  CHECK(r->proposal[1] == "+ fn try_push(Frame[], int) -> bool");
  CHECK(project::parse_report_text(project::write_report(*r), "r2.ksl").has_value());
}

TEST_CASE("model: report status must be known") {
  auto r = project::parse_report_text("@report T-0001\nstatus maybe\n", "r.ksl");
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "S04");
}

TEST_CASE("model: change with diff") {
  auto c = project::parse_change_text(R"(@change C-0003
from    orchestrator T-0051
reason  reverb requested; no existing block provides it
status  pending
--- diff
+ @block dsp.reverb
+ purpose apply Schroeder reverb to frames
~ @block dsp.chain
+ call    dsp.reverb:process
)",
                             "C-0003.ksl");
  REQUIRE(c);
  CHECK(c->from.value == "orchestrator T-0051");
  CHECK(c->status.value == "pending");
  REQUIRE(c->diff.size() == 4);
  CHECK(c->diff[2].op == '~');
  CHECK(c->diff[3].text == "call    dsp.reverb:process");
}

TEST_CASE("model: hist keeps the last 10 entries and folds older ones") {
  project::Block b;
  b.id = "a";
  for (int i = 1; i <= 13; ++i) b.add_hist("T-" + std::to_string(1000 + i), "fix " + std::to_string(i));
  REQUIRE(b.hist.size() == 11);
  CHECK(b.hist[0].ticket == "summary");
  CHECK(b.hist[0].text == "3 earlier entries T-1001..T-1003");
  CHECK(b.hist[1].ticket == "T-1004");
  CHECK(b.hist[10].ticket == "T-1013");
  b.add_hist("T-1014", "fix 14");
  CHECK(b.hist[0].text == "4 earlier entries T-1001..T-1004");
  CHECK(b.hist.size() == 11);
  auto reparsed = project::parse_block_text(project::write_block(b), "a.ksl");
  REQUIRE(reparsed);
  CHECK(reparsed->hist.size() == 11);
}

TEST_CASE("model: directive table covers every card directive in canonical order") {
  std::vector<std::string> names;
  for (const auto& d : project::directive_table()) {
    if (d.record == "block") names.emplace_back(d.name);
  }
  CHECK(names == std::vector<std::string>{"purpose", "kind", "thread", "est", "lang", "origin", "files", "box", "border", "in", "out", "fn", "call", "use",
                                          "state", "inv", "note", "area", "part", "give", "need", "proof", "hist"});
}

TEST_CASE("model: the line origin names the blocks a taken one works with (ADR 0123)") {
  const std::string card = "@block web.login\norigin  shop:login@1 lang=python takes=web.passwords,sessions\n";
  const auto b = block(card);
  CHECK(b.from_shop()->takes == std::vector<std::string>{"web.passwords", "sessions"});
  CHECK(project::write_block(b) == card);
  CHECK(block("@block a\norigin shop:login takes=b base=sqlite\n").origin.value == "shop:login base=sqlite takes=b");
  CHECK(block("@block a\norigin shop:cache@2\n").from_shop()->takes.empty());
  for (const char* wrong : {"takes=", "takes=A", "takes=a,", "takes=a takes=b", "takes=a.b."}) {
    CHECK_MESSAGE(block_error("@block a\norigin shop:cache " + std::string(wrong) + "\n").code == "S04", wrong);
  }
}

TEST_CASE("model: a change says the language it settles and the folders its blocks come from (ADR 0123)") {
  const std::string text = "@change C-0007\nfrom    human\nreason  takes login\nlang    python html\nfolder  /home/me/my blocks\nfolder  nodes\nstatus  pending\n--- diff\n+ @block a\n";
  const auto c = project::parse_change_text(text, "C-0007.ksl");
  REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
  CHECK(c->lang.value == "python html");
  REQUIRE(c->folders.size() == 2);
  CHECK(c->folders[0].value == "/home/me/my blocks");
  CHECK(project::write_change(*c) == text);
}

TEST_CASE("model: a box, the card of code nobody has cut (ADR 0124)") {
  const std::string text = "@block code\npurpose old code\nkind    leaf\nthread  any\nfiles   ./ libs/SDL/ src/a.c\nbox     open\n";
  auto b = project::parse_block_text(text, "code");
  REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
  CHECK(b->box == project::Box::Open);
  CHECK(project::write_block(*b) == text);
  b->inside = {"src/b.c"};
  CHECK(b->file_list() == std::vector<std::string>{"src/a.c", "src/b.c"});
  CHECK(b->folders() == std::vector<std::string>{"", "libs/SDL/"});
  CHECK(project::write_block(*b) == text);
  CHECK(project::parse_block_text("@block c\npurpose p\nkind leaf\nfiles libs/\nbox closed\n", "c")->box == project::Box::Closed);
  for (const char* wrong : {"box half", "box", "files ../x/", "files /x/", "files a//b/", "files .", "files x/./"}) {
    CAPTURE(wrong);
    CHECK_FALSE(project::parse_block_text(std::string("@block c\npurpose p\nkind leaf\n") + wrong + "\n", "c"));
  }
}

TEST_CASE("model: how the border of a piece cut out of a box is tested (ADR 0124)") {
  const auto card = [](const std::string& line) { return "@block hash\npurpose hashes\nkind    leaf\nfiles   hash.c\n" + line + "\n"; };
  const auto read = [&](const std::string& line) {
    auto b = project::parse_block_text(card(line), "hash");
    REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
    REQUIRE(b->border);
    CHECK(project::write_block(*b) == card(line));
    return *b->border;
  };
  CHECK(read(R"(border  "cc tests/border/hash/t.c hash.c -o {out}/t && {out}/t")").command == "cc tests/border/hash/t.c hash.c -o {out}/t && {out}/t");
  CHECK(read(R"(border  none "it opens a window")").why_none == "it opens a window");
  const auto wanted = read("border  wanted");
  CHECK((wanted.command.empty() && wanted.why_none.empty()));
  for (const char* wrong : {"border", "border none", "border \"\"", "border none \"\"", "border make", "border \"a\" \"b\"", "border none x"}) {
    CAPTURE(wrong);
    CHECK_FALSE(project::parse_block_text(card(wrong), "hash"));
  }
}
