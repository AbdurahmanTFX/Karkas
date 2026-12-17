// The prototype (docs/adr/0035): the sketch file, its own problems, and the check — without a
// model — that a schema keeps its blocks and dependencies.
#include <doctest/doctest.h>

#include "kk/agents/engine.hpp"
#include "kk/agents/prototype.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"
#include "scripted.hpp"

using namespace kk;

namespace {

agents::Sketch player() {
  agents::Sketch s;
  s.idea = "a WAV player with effects";
  s.blocks = {{"io", "read and write WAV files", "group", 0, 0},
              {"stream", "", "", 200, 0},
              {"dsp", "effects", "group", 400, 0},
              {"app", "", "entry", 0, 200}};
  s.links = {{"app", "io", ""}, {"io", "stream", "frames"}, {"stream", "dsp", ""}};
  return s;
}

}  // namespace

TEST_CASE("prototype: the sketch file round-trips and an absent one is empty") {
  test::TempDir d{"proto"};
  auto none = agents::load_sketch(d.path());
  REQUIRE(none);
  CHECK(none->empty());
  auto s = player();
  s.map["stream"] = "transport";
  s.sent = "design";
  s.sent_at = 42;
  REQUIRE(agents::save_sketch(d.path(), s));
  auto back = agents::load_sketch(d.path());
  REQUIRE(back);
  CHECK(back->idea == s.idea);
  REQUIRE(back->blocks.size() == 4);
  CHECK(back->blocks[1].x == doctest::Approx(200));
  CHECK(back->blocks[0].kind == "group");
  REQUIRE(back->links.size() == 3);
  CHECK(back->links[1].note == "frames");
  CHECK(back->map.at("stream") == "transport");
  CHECK(back->sent == "design");
  REQUIRE(agents::clear_sketch(d.path()));
  CHECK(agents::load_sketch(d.path())->empty());
}

TEST_CASE("prototype: problems of the sketch itself") {
  auto s = player();
  CHECK(agents::sketch_problems(s, {}).empty());
  auto bad = s;
  bad.blocks[1].name = "Stream";
  CHECK(core::contains(agents::sketch_problems(bad, {}), "not a block name"));
  bad = s;
  bad.blocks.push_back({"io", "", "", 0, 0});
  CHECK(core::contains(agents::sketch_problems(bad, {}), "twice"));
  bad = s;
  bad.links.push_back({"app", "nowhere", ""});
  CHECK(core::contains(agents::sketch_problems(bad, {}), "neither drawn nor a block"));
  CHECK(agents::sketch_problems(bad, {"nowhere"}).empty());  // a link to a block that exists
  bad = s;
  bad.links.push_back({"io", "stream", ""});
  CHECK(core::contains(agents::sketch_problems(bad, {}), "drawn twice"));
  CHECK(core::contains(agents::sketch_problems(s, {"io"}), "exists already"));
  CHECK(core::contains(agents::sketch_problems(agents::Sketch{}, {}), "no blocks"));
  // Inside a group the ids carry the group.
  agents::Sketch g;
  g.scope = "dsp";
  g.blocks = {{"echo", "", "", 0, 0}, {"gain", "", "", 0, 0}};
  g.links = {{"dsp.echo", "dsp.gain", ""}};
  CHECK(agents::sketch_problems(g, {"dsp"}).empty());
  CHECK(core::contains(agents::sketch_text(g), "block dsp.echo"));
  CHECK(core::contains(agents::sketch_text(g), "dep   dsp.echo -> dsp.gain"));
}

TEST_CASE("prototype: a schema keeps the sketch, a rename through the map, links through subtrees") {
  auto s = player();
  agents::SchemaShape shape;
  shape.blocks = {"io", "io.reader", "transport", "transport.ring", "dsp", "app", "shared", "shared.types"};
  shape.childless_groups = {"dsp"};
  shape.links = {{"app", "io.reader"}, {"io.reader", "transport.ring"}};
  // stream was renamed to transport: without the map it is missing.
  auto c = agents::check_sketch(s, shape);
  CHECK(c.found.at("stream").empty());
  CHECK(c.kept_blocks() == 3);
  REQUIRE(c.gaps.size() == 1);
  CHECK(c.gaps[0] == "block stream is not in the schema");
  s.map["stream"] = "transport";
  c = agents::check_sketch(s, shape);
  CHECK(c.gaps.empty());
  CHECK(c.found.at("stream") == "transport");
  REQUIRE(c.links.size() == 3);
  CHECK(c.links[0] == 1);   // app -> io by app -> io.reader
  CHECK(c.links[1] == 1);   // io -> stream by io.reader -> transport.ring
  CHECK(c.links[2] == -1);  // stream -> dsp: dsp is not expanded yet
  // dsp expanded without a link from the stream: the dependency is a gap now.
  shape.childless_groups.clear();
  shape.blocks.insert("dsp.echo");
  c = agents::check_sketch(s, shape);
  REQUIRE(c.gaps.size() == 1);
  CHECK(c.gaps[0] == "dependency stream -> dsp is not kept");
  // A link in the other direction keeps it too.
  shape.links.emplace_back("dsp.echo", "transport.ring");
  CHECK(agents::check_sketch(s, shape).gaps.empty());
}

TEST_CASE("prototype: a gap is explained when the deviations name it, and the map is parsed from the architect lines") {
  auto s = player();
  agents::SchemaShape shape;
  shape.blocks = {"io", "dsp", "app"};  // no links at all
  auto c = agents::check_sketch(s, shape);
  REQUIRE(c.gaps.size() == 2);  // stream is missing (its links are not gaps of their own), app -> io is not kept
  auto open = agents::unexplained_gaps(s, c, "");
  CHECK(open.size() == c.gaps.size());
  // "streaming" does not name "stream".
  CHECK(agents::unexplained_gaps(s, c, "streaming is done by io").size() == open.size());
  auto left = agents::unexplained_gaps(s, c, "stream: merged into io, the reader thread pushes frames itself.");
  REQUIRE(left.size() == 1);
  CHECK(left[0] == "dependency app -> io is not kept");
  CHECK(agents::unexplained_gaps(s, c, "stream merged into io. app reads io through the CLI only.").empty());
  auto m = agents::parse_sketch_map("stream -> transport\n dsp => effects; app: main , bad line, x.y = x.z");
  CHECK(m.size() == 4);
  CHECK(m.at("stream") == "transport");
  CHECK(m.at("dsp") == "effects");
  CHECK(m.at("app") == "main");
  CHECK(m.at("x.y") == "x.z");
}

TEST_CASE("prototype: the task for a level that has blocks names the blocks and the dependencies") {
  agents::Sketch g;
  g.scope = "dsp";
  g.idea = "a reverb after the echo";
  g.blocks = {{"reverb", "Schroeder reverb", "leaf", 0, 0}};
  g.links = {{"dsp.echo", "dsp.reverb", "frames"}};
  auto t = agents::sketch_task(g);
  CHECK(core::contains(t, "a reverb after the echo"));
  CHECK(core::contains(t, "dsp.reverb (Schroeder reverb)"));
  CHECK(core::contains(t, "dsp.echo -> dsp.reverb (frames)"));
}

TEST_CASE("prototype: the architect keeps the prototype or explains each gap, and offers a variant as a change") {
  test::TempDir d{"proto_design"};
  test::write(d / "project.ksl", "@project calc\nlang    cpp\nstd     c++20\ntest    doctest\n");
  test::ScriptedModel model;
  test::FakeTests tests;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(d.path(), test::test_config(), o);
  REQUIRE(e);
  agents::Sketch s;
  s.idea = "calculator on the command line";
  s.blocks = {{"app", "", "entry", 0, 0}, {"parser", "reads an expression", "", 200, 0}, {"calc", "evaluates it", "leaf", 400, 0}};
  s.links = {{"app", "parser", ""}, {"app", "calc", ""}};
  REQUIRE(agents::save_sketch(d.path(), s));
  model.tool("write_card", {{"block", "calc"},
                            {"ksl", "@block calc\npurpose parse and evaluate an expression\nkind    leaf\nthread  main\nfn      eval(string) -> double\n"}});
  model.tool("write_card", {{"block", "app"}, {"ksl", "@block app\npurpose command line\nkind    entry\nthread  main\ncall    calc:eval\n"}});
  model.tool("propose_alternative", {{"title", "a history of results"},
                                     {"reason", "the idea mentions repeating the last result; a leaf keeps it"},
                                     {"diff", "+ @block history\n+ purpose remembers the last results\n+ kind    leaf\n+ thread  main\n"}});
  model.tool("report", {{"status", "done"}, {"summary", "two blocks"}});  // refused: parser is missing, unexplained
  model.tool("report", {{"status", "done"}, {"summary", "two blocks"},
                        {"deviations", "parser: parsing is half of evaluating here, calc does both (one job: a line to a number)"}});
  auto r = (*e)->design("", &s);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(model.calls.size() == 5);
  auto first = test::ScriptedModel::request_text(model.calls[0].req);
  CHECK(core::contains(first, "calculator on the command line"));
  CHECK(core::contains(first, "PROTOTYPE"));
  CHECK(core::contains(first, "block parser \"reads an expression\""));
  CHECK(core::contains(first, "propose_alternative"));
  auto after_refusal = test::ScriptedModel::request_text(model.calls[4].req);
  CHECK(core::contains(after_refusal, "the human's prototype is not kept: block parser is not in the schema"));
  CHECK(core::contains(*r, "prototype: 2/3 blocks kept, 1/2 dependencies kept"));
  CHECK(core::contains(*r, "deviations: parser: parsing is half"));
  CHECK(core::contains(*r, "alternative C-0001 a history of results"));
  CHECK(core::contains(test::read(d / "project.ksl"), "idea    calculator on the command line"));
  CHECK(core::contains(test::read(d / ".karkas/changes/C-0001.ksl"), "from    architect prototype"));
  CHECK_FALSE(std::filesystem::exists(d / "blocks/history"));  // only proposed
  auto saved = agents::load_sketch(d.path());
  REQUIRE(saved);
  CHECK(saved->sent == "design");
}

TEST_CASE("prototype: a group drawn at the top level gets the prototype's dependencies when it is expanded") {
  test::TempDir d{"proto_expand"};
  test::write(d / "project.ksl", "@project calc\nlang    cpp\nstd     c++20\ntest    doctest\n");
  test::write(d / "blocks/app/block.ksl", "@block app\npurpose command line\nkind    entry\nthread  main\n");
  test::write(d / "blocks/core/block.ksl", "@block core\npurpose arithmetic\nkind    group\n");
  agents::Sketch s;
  s.blocks = {{"app", "", "entry", 0, 0}, {"core", "", "group", 200, 0}};
  s.links = {{"app", "core", "expressions"}};
  s.sent = "design";
  REQUIRE(agents::save_sketch(d.path(), s));
  test::ScriptedModel model;
  test::FakeTests tests;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto e = agents::Engine::create(d.path(), test::test_config(), o);
  REQUIRE(e);
  model.tool("report", {{"status", "done"}});
  REQUIRE((*e)->expand("core", false));
  auto task = test::ScriptedModel::request_text(model.calls[0].req);
  CHECK(core::contains(task, "The human's prototype also asks for these dependencies of core"));
  CHECK(core::contains(task, "app -> core (expressions)"));
}

TEST_CASE("prototype: where a sketch goes - design, expand, a task, or only what the schema lacks") {
  agents::Sketch s = player();
  agents::SchemaShape none;
  auto p = agents::plan_prototype_send(s, none, false);
  CHECK(p.error.empty());
  CHECK(p.args == std::vector<std::string>{"design", "--sketch"});
  CHECK(p.sent == "design");
  auto no_idea = s;
  no_idea.idea.clear();
  CHECK(core::contains(agents::plan_prototype_send(no_idea, none, false).error, "write the idea"));
  CHECK(agents::plan_prototype_send(no_idea, none, true).error.empty());  // project.ksl has one
  // Inside an empty group: expand it.
  agents::Sketch g;
  g.scope = "dsp";
  g.blocks = {{"echo", "", "", 0, 0}};
  agents::SchemaShape shape;
  shape.blocks = {"dsp", "app"};
  shape.groups = {"dsp"};
  shape.childless_groups = {"dsp"};
  p = agents::plan_prototype_send(g, shape, true);
  CHECK(p.args == std::vector<std::string>{"expand", "dsp", "--sketch"});
  // A group with blocks: a task for the orchestrator, limited to it.
  shape.blocks.insert("dsp.gain");
  shape.childless_groups.clear();
  p = agents::plan_prototype_send(g, shape, true);
  REQUIRE(p.args.size() == 4);
  CHECK(p.args[0] == "task");
  CHECK(p.args[1] == "--block");
  CHECK(p.args[2] == "dsp");
  CHECK(core::contains(p.args[3], "dsp.echo"));
  CHECK(p.sent == "task");
  // A dependency drawn from a block outside the group: that block's card may change too (ADR 0072).
  g.links = {{"app", "dsp.echo"}};
  p = agents::plan_prototype_send(g, shape, true);
  REQUIRE(p.args.size() == 6);
  CHECK(p.args[3] == "--block");
  CHECK(p.args[4] == "app");
  g.links.clear();
  // Not a group / gone.
  g.scope = "app";
  CHECK(core::contains(agents::plan_prototype_send(g, shape, true).error, "not a group"));
  g.scope = "gone";
  CHECK(core::contains(agents::plan_prototype_send(g, shape, true).error, "not a block any more"));
  // Sent before: only what is missing goes; nothing missing is said.
  auto sent = player();
  sent.sent = "design";
  agents::SchemaShape after;
  after.blocks = {"app", "io", "stream", "dsp"};
  after.groups = {"io", "dsp"};
  after.links = {{"app", "io"}, {"io", "stream"}, {"stream", "dsp"}};
  CHECK(core::contains(agents::plan_prototype_send(sent, after, true).error, "everything of the prototype is in the schema"));
  after.blocks.erase("dsp");
  after.links.pop_back();
  p = agents::plan_prototype_send(sent, after, true);
  CHECK(p.sent == "task");
  CHECK(core::contains(p.text, "new blocks dsp (effects)"));
  CHECK_FALSE(core::contains(p.text, "app ->"));
  // The report names each block and dependency with its state.
  auto rep = agents::sketch_report(sent, after);
  CHECK(core::contains(rep, "kept    app"));
  CHECK(core::contains(rep, "missing dsp"));
  CHECK(core::contains(rep, "kept    io -> stream"));
}

TEST_CASE("prototype: a sketch written by an agent gets ids and places") {
  auto s = agents::sketch_from_json(R"({"level": "dsp", "idea": "more effects",
      "blocks": [{"name": "echo"}, {"name": "reverb", "purpose": "room"}, {"name": "mixer", "kind": "leaf"}],
      "dependencies": [{"from": "echo", "to": "reverb"}, {"from": "reverb", "to": "mixer", "note": "wet"}, {"from": "mixer", "to": "app"}]})");
  REQUIRE(s);
  CHECK(s->scope == "dsp");
  REQUIRE(s->links.size() == 3);
  CHECK(s->links[0].from == "dsp.echo");
  CHECK(s->links[1].to == "dsp.mixer");
  CHECK(s->links[2].to == "app");  // not a block of the sketch: an existing block
  agents::lay_out_sketch(*s);
  CHECK(s->blocks[0].x == doctest::Approx(0));
  CHECK(s->blocks[1].x == doctest::Approx(320));
  CHECK(s->blocks[2].x == doctest::Approx(640));
  CHECK_FALSE(agents::sketch_from_json("[1, 2]"));
  auto top = agents::sketch_from_json(R"({"level": "root", "blocks": [{"name": "a"}, {"name": "b"}]})");
  REQUIRE(top);
  CHECK(top->scope.empty());
  agents::lay_out_sketch(*top);
  CHECK(top->blocks[1].y == doctest::Approx(170));  // the same column, the next row
}

TEST_CASE("prototype: a block of the sketch has functions and ports, kept in its file and read by the architect") {
  test::TempDir d{"proto_ports"};
  auto s = player();
  s.blocks[1].ports = {{"fn", "next_frame", "() -> Frame"}, {"in", "frames", "Frame[]"}, {"out", "level", ""}};
  REQUIRE(agents::save_sketch(d.path(), s));
  auto back = agents::load_sketch(d.path());
  REQUIRE(back);
  REQUIRE(back->blocks[1].ports.size() == 3);
  CHECK(back->blocks[1].ports[0].dir == "fn");
  CHECK(back->blocks[1].ports[0].name == "next_frame");
  CHECK(back->blocks[1].ports[0].type == "() -> Frame");
  CHECK(back->blocks[1].ports[2].type.empty());
  CHECK(back->blocks[0].ports.empty());
  // The architect reads them as the lines of a card under their block, and the task names them.
  const auto text = agents::sketch_text(s);
  CHECK(core::contains(text, "block stream\n  fn    next_frame() -> Frame\n  in    frames Frame[]\n  out   level\n"));
  CHECK(core::contains(agents::sketch_task(s), "stream (fn next_frame() -> Frame, in frames Frame[], out level)"));
  // An agent writes them too (kk_prototype).
  auto j = agents::sketch_from_json(R"({"blocks": [{"name": "a", "ports": [{"dir": "fn", "name": "go", "type": "(n: int) -> void"}]}]})");
  REQUIRE(j);
  REQUIRE(j->blocks[0].ports.size() == 1);
  CHECK(j->blocks[0].ports[0].type == "(n: int) -> void");
}

TEST_CASE("prototype: problems of the functions and ports of a sketch block") {
  auto s = player();
  s.blocks[1].ports = {{"fn", "next_frame", ""}};
  CHECK(agents::sketch_problems(s, {}).empty());
  auto bad = s;
  bad.blocks[1].ports.push_back({"fn", "Next", ""});
  CHECK(core::contains(agents::sketch_problems(bad, {}), "stream: 'Next' is not a name"));
  bad = s;
  bad.blocks[1].ports.push_back({"call", "x", ""});
  CHECK(core::contains(agents::sketch_problems(bad, {}), "stream: a port is fn, in or out, not 'call'"));
  bad = s;
  bad.blocks[1].ports.push_back({"fn", "next_frame", "() -> int"});
  CHECK(core::contains(agents::sketch_problems(bad, {}), "stream: fn next_frame is there twice"));
  // The same name as data in and as a function is two different ports.
  bad = s;
  bad.blocks[1].ports.push_back({"in", "next_frame", ""});
  CHECK(agents::sketch_problems(bad, {}).empty());
}

TEST_CASE("prototype: the functions of a sketch block are kept by its block or, when it became a group, by a block inside it") {
  auto s = player();
  s.blocks[1].ports = {{"fn", "next_frame", "() -> Frame"}, {"in", "frames", ""}};
  agents::SchemaShape shape;
  shape.blocks = {"io", "stream", "dsp", "app"};
  shape.links = {{"app", "io"}, {"io", "stream"}, {"stream", "dsp"}};
  shape.ports["stream"] = {"in frames"};
  auto c = agents::check_sketch(s, shape);
  CHECK(c.ports_total == 2);
  CHECK(c.ports_kept == 1);
  REQUIRE(c.gaps.size() == 1);
  CHECK(c.gaps[0] == "fn stream.next_frame is not kept");
  // Explained by naming the function.
  CHECK(agents::unexplained_gaps(s, c, "").size() == 1);
  CHECK(agents::unexplained_gaps(s, c, "next_frame is the ring's job now").empty());
  // stream became a group: its child has the function.
  shape.groups = {"stream"};
  shape.blocks.insert("stream.ring");
  shape.ports["stream.ring"] = {"fn next_frame"};
  c = agents::check_sketch(s, shape);
  CHECK(c.ports_kept == 2);
  CHECK(c.gaps.empty());
  // A block that is not there: its functions are not gaps of their own.
  shape.blocks.erase("stream");
  CHECK(agents::check_sketch(s, shape).gaps == std::vector<std::string>{"block stream is not in the schema"});
  s.sent = "design";
  CHECK(core::contains(agents::sketch_report(s, shape), "0/2 functions and ports"));
}

TEST_CASE("prototype: a function or port typed as a line of a card") {
  auto f = agents::sketch_port("fn", "  update(dt: float) -> void ");
  CHECK(f.dir == "fn");
  CHECK(f.name == "update");
  CHECK(f.type == "(dt: float) -> void");
  CHECK(agents::port_line(f) == "fn update(dt: float) -> void");
  CHECK(agents::sketch_port("fn", "reset").type.empty());
  CHECK(agents::sketch_port("fn", "size -> int").type == "-> int");
  CHECK(agents::port_line(agents::sketch_port("fn", "size -> int")) == "fn size -> int");
  auto in = agents::sketch_port("in", "frames Frame[]");
  CHECK(in.name == "frames");
  CHECK(in.type == "Frame[]");
  CHECK(agents::sketch_port("out", "level: float").type == "float");
  CHECK(agents::sketch_port("out", "level").type.empty());
  // A name that is not one stays as typed, for the check to name it.
  CHECK(agents::sketch_port("fn", "Big Thing").name == "Big");
}

TEST_CASE("prototype: a dependency drawn to a function of a sketch block names it") {
  test::TempDir d{"proto_link_ports"};
  auto s = player();
  s.blocks[1].ports = {{"fn", "next_frame", ""}};
  s.links[1].to_port = "fn next_frame";
  s.links[0].from_port = "out cmd";
  REQUIRE(agents::save_sketch(d.path(), s));
  auto back = agents::load_sketch(d.path());
  REQUIRE(back);
  CHECK(back->links[1].to_port == "fn next_frame");
  CHECK(back->links[0].from_port == "out cmd");
  CHECK(back->links[2].to_port.empty());
  const auto text = agents::sketch_text(s);
  CHECK(core::contains(text, "dep   io -> stream (fn next_frame) \"frames\"\n"));
  CHECK(core::contains(text, "dep   app (out cmd) -> io\n"));
  CHECK(core::contains(agents::sketch_task(s), "io -> stream (fn next_frame) (frames)"));
}
