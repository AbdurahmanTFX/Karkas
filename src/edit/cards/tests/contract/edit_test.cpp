#include <doctest/doctest.h>

#include <filesystem>
#include <map>
#include <string>

#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/edit.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {
project::Schema load(const test::TempDir& d) {
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  return *s;
}
void no_errors(const test::TempDir& d, std::vector<std::string> tolerate = {}) {
  for (const auto& i : project::check_schema(load(d))) {
    if (i.severity != 'E') continue;
    if (std::find(tolerate.begin(), tolerate.end(), i.code) != tolerate.end()) continue;
    FAIL(i.str());
  }
}
edit::AppliedEdit apply(const test::TempDir& d, const kk::Result<edit::EditOp>& op) {
  REQUIRE_MESSAGE(op, (op ? "" : op.error().message));
  auto a = edit::apply_edit(d.path(), *op);
  REQUIRE_MESSAGE(a, (a ? "" : a.error().message));
  return *a;
}
}  // namespace

TEST_CASE("edit: add a leaf and a group, undo restores the files (stage 9)") {
  test::FixtureCopy p("wavkit");
  auto op = edit::op_add_block(load(p), "dsp", "reverb", project::BlockKind::Leaf, "apply Schroeder reverb to frames");
  REQUIRE(op);
  CHECK(base::contains(edit::preview_edit(p.path(), *op), "+purpose apply Schroeder reverb to frames"));
  auto a = apply(p, op);
  CHECK(std::filesystem::exists(p / "blocks/dsp/reverb/block.ksl"));
  no_errors(p);
  REQUIRE(edit::undo_edit(p.path(), a));
  CHECK_FALSE(std::filesystem::exists(p / "blocks/dsp/reverb"));
  auto g = apply(p, edit::op_add_block(load(p), "", "fx", project::BlockKind::Group, "extra effects"));
  CHECK(std::filesystem::exists(p / "blocks/fx/block.ksl"));
  no_errors(p, {"E06"});
  CHECK_FALSE(edit::op_add_block(load(p), "dsp.gain", "x", project::BlockKind::Leaf, "p"));  // parent is a leaf
  CHECK_FALSE(edit::op_add_block(load(p), "dsp", "gain", project::BlockKind::Leaf, "p"));    // exists
}

TEST_CASE("edit: ports - add, remove (links to it are cut), undo") {
  test::FixtureCopy p("wavkit");
  auto before = test::read(p / "blocks/stream/ring/block.ksl");
  auto a = apply(p, edit::op_add_port(load(p), "dsp.gain", project::PortDir::Out, "level", "float"));
  CHECK(base::contains(test::read(p / "blocks/dsp/gain/block.ksl"), "out     level float"));
  auto f = apply(p, edit::op_add_port(load(p), "dsp.gain", project::PortDir::Fn, "", "reset() -> void"));
  CHECK(base::contains(test::read(p / "blocks/dsp/gain/block.ksl"), "fn      reset() -> void"));
  auto r = apply(p, edit::op_remove_port(load(p), "stream.pump", "frames"));
  CHECK_FALSE(base::contains(test::read(p / "blocks/stream/pump/block.ksl"), "out     frames"));
  CHECK(base::contains(test::read(p / "blocks/stream/ring/block.ksl"), "in      push Frame[] sync=lock_free rate=48k/s"));
  no_errors(p);
  REQUIRE(edit::undo_edit(p.path(), r));
  CHECK(test::read(p / "blocks/stream/ring/block.ksl") == before);
  CHECK_FALSE(edit::op_add_port(load(p), "dsp", project::PortDir::In, "x", "T"));  // group
}

TEST_CASE("edit: connect out -> in and fn -> call on the picture") {
  test::FixtureCopy p("wavkit");
  apply(p, edit::op_connect(load(p), "stream.ring", "pop", "mix"));
  CHECK(base::contains(test::read(p / "blocks/mix/block.ksl"), "in      pop Frame[] from=stream.ring:pop"));
  apply(p, edit::op_connect(load(p), "dsp.gain", "set_gain", "mix"));
  CHECK(base::contains(test::read(p / "blocks/mix/block.ksl"), "call    dsp.gain:set_gain"));
  // Onto an existing in port: it gains from=.
  apply(p, edit::op_add_port(load(p), "io.writer", project::PortDir::In, "aux", "Frame[]"));
  apply(p, edit::op_connect(load(p), "stream.ring", "pop", "io.writer", "aux"));
  CHECK(base::contains(test::read(p / "blocks/io/writer/block.ksl"), "in      aux Frame[] from=stream.ring:pop"));
  no_errors(p);
  CHECK_FALSE(edit::op_connect(load(p), "stream", "x", "dsp"));  // groups
  CHECK_FALSE(edit::op_connect(load(p), "dsp.gain", "set_gain", "mix"));  // duplicate call
}

TEST_CASE("edit: rename moves the folder and updates every reference, undo moves it back") {
  test::FixtureCopy p("wavkit");
  auto chain = test::read(p / "blocks/dsp/chain/block.ksl");
  auto op = edit::op_rename(load(p), "stream.ring", "buffer");
  REQUIRE(op);
  CHECK(base::contains(edit::preview_edit(p.path(), *op), "move blocks/stream/ring -> blocks/stream/buffer"));
  auto a = apply(p, op);
  CHECK(std::filesystem::exists(p / "blocks/stream/buffer/impl/ring.cpp"));
  CHECK(base::contains(test::read(p / "blocks/stream/buffer/block.ksl"), "@block stream.buffer"));
  CHECK(base::contains(test::read(p / "blocks/dsp/chain/block.ksl"), "from=stream.buffer:pop"));
  no_errors(p);
  REQUIRE(edit::undo_edit(p.path(), a));
  CHECK(std::filesystem::exists(p / "blocks/stream/ring/block.ksl"));
  CHECK(test::read(p / "blocks/dsp/chain/block.ksl") == chain);
  // A group rename carries its children.
  apply(p, edit::op_rename(load(p), "dsp", "fx"));
  CHECK(base::contains(test::read(p / "blocks/fx/chain/block.ksl"), "call    fx.gain:process"));
  CHECK(base::contains(test::read(p / "blocks/mix/block.ksl"), "from=fx.chain:out"));
  no_errors(p);
}

TEST_CASE("edit: merge and split") {
  test::FixtureCopy p("wavkit");
  apply(p, edit::op_add_block(load(p), "dsp", "tone", project::BlockKind::Leaf, "generate a test tone"));
  apply(p, edit::op_add_port(load(p), "dsp.tone", project::PortDir::Fn, "", "tone(float) -> void"));
  apply(p, edit::op_connect(load(p), "dsp.tone", "tone", "dsp.chain"));
  test::write(p / "blocks/dsp/tone/block.ksl", test::read(p / "blocks/dsp/tone/block.ksl") + "origin  shop:tone@1\n");
  auto m = apply(p, edit::op_merge(load(p), "dsp.gain", "dsp.tone"));
  CHECK_FALSE(base::contains(test::read(p / "blocks/dsp/gain/block.ksl"), "origin"));  // the kept block is no node of the shop
  CHECK_FALSE(std::filesystem::exists(p / "blocks/dsp/tone"));
  CHECK(base::contains(test::read(p / "blocks/dsp/gain/block.ksl"), "fn      tone(float) -> void"));
  CHECK(base::contains(test::read(p / "blocks/dsp/chain/block.ksl"), "call    dsp.gain:tone"));
  no_errors(p);
  CHECK_FALSE(edit::op_merge(load(p), "dsp.gain", "dsp.echo"));  // echo has code
  auto s = apply(p, edit::op_split(load(p), "dsp.echo", "echo_cfg", {"set_params"}));
  CHECK(base::contains(test::read(p / "blocks/dsp/echo_cfg/block.ksl"), "fn      set_params(size_t, float, float) -> void"));
  CHECK_FALSE(base::contains(test::read(p / "blocks/dsp/echo/block.ksl"), "set_params"));
  no_errors(p);
  REQUIRE(edit::undo_edit(p.path(), s));
  CHECK(base::contains(test::read(p / "blocks/dsp/echo/block.ksl"), "set_params"));
  CHECK_FALSE(std::filesystem::exists(p / "blocks/dsp/echo_cfg"));
}

TEST_CASE("edit: remove links of every kind") {
  test::FixtureCopy p("wavkit");
  apply(p, edit::op_disconnect(load(p), "data", "stream.ring", "pop", "dsp.chain", "in"));
  CHECK(base::contains(test::read(p / "blocks/dsp/chain/block.ksl"), "in      in Frame[] sync=lock_free\n"));
  apply(p, edit::op_disconnect(load(p), "call", "dsp.chain", "", "dsp.echo", "process"));
  CHECK_FALSE(base::contains(test::read(p / "blocks/dsp/chain/block.ksl"), "dsp.echo"));
  apply(p, edit::op_disconnect(load(p), "use", "mix", "", "shared.types", ""));
  CHECK_FALSE(base::contains(test::read(p / "blocks/mix/block.ksl"), "use"));
  no_errors(p);
  CHECK_FALSE(edit::op_disconnect(load(p), "call", "mix", "", "dsp.gain", "process"));
}

TEST_CASE("edit: move a block under another group and set its purpose") {
  test::FixtureCopy p("wavkit");
  apply(p, edit::op_add_block(load(p), "root", "audio", project::BlockKind::Group, "audio processing", ""));
  auto op = edit::op_move(load(p), "dsp", "audio");
  REQUIRE(op);
  CHECK(base::contains(edit::preview_edit(p.path(), *op), "move blocks/dsp -> blocks/audio/dsp"));
  auto a = apply(p, op);
  CHECK(base::contains(test::read(p / "blocks/audio/dsp/chain/block.ksl"), "@block audio.dsp.chain"));
  CHECK(base::contains(test::read(p / "blocks/mix/block.ksl"), "from=audio.dsp.chain:out"));
  no_errors(p);
  // Back to the top level, which leaves audio empty (allowed, then removed).
  apply(p, edit::op_move(load(p), "audio.dsp", "root"));
  CHECK(base::contains(test::read(p / "blocks/mix/block.ksl"), "from=dsp.chain:out"));
  apply(p, edit::op_remove_block(load(p), "audio"));
  no_errors(p);
  CHECK_FALSE(edit::op_move(load(p), "dsp", "dsp.chain"));  // not a group / into itself
  CHECK_FALSE(edit::op_move(load(p), "dsp", "root"));       // already there
  CHECK_FALSE(edit::op_move(load(p), "stream.ring", "dsp.gain"));
  apply(p, edit::op_set_purpose(load(p), "mix", "sums the tracks into one stream"));
  CHECK(base::contains(test::read(p / "blocks/mix/block.ksl"), "purpose sums the tracks into one stream"));
  no_errors(p);
}

TEST_CASE("edit: a script of edits in one go, stops at the first failing line") {
  test::FixtureCopy p("wavkit");
  auto r = edit::apply_edit_script(p.path(), "# regroup\n"
                                               "add-group audio \"audio processing: \\\"dsp\\\" and mixing\"\n"
                                               "move dsp audio\n"
                                               "move mix audio\n"
                                               "purpose audio.mix \"sums the tracks into one stream\"\n");
  CHECK(r.error.empty());
  CHECK(r.applied == 4);
  CHECK(base::contains(test::read(p / "blocks/audio/block.ksl"), "audio processing: \"dsp\" and mixing"));
  CHECK(base::contains(test::read(p / "blocks/audio/mix/block.ksl"), "purpose sums the tracks into one stream"));
  no_errors(p);
  auto bad = edit::apply_edit_script(p.path(), "move audio.dsp root\nmove nowhere audio\nmove stream audio\n");
  CHECK(bad.applied == 1);
  CHECK(bad.error.starts_with("line 2: "));
  CHECK(std::filesystem::exists(p / "blocks/stream/block.ksl"));  // line 3 was not run
  CHECK(edit::apply_edit_script(p.path(), "teleport x y\n").error.starts_with("line 1: unknown command"));
  CHECK(edit::apply_edit_script(p.path(), "move x\n").error.starts_with("line 1: wrong number of arguments"));
}

TEST_CASE("edit: a script is shown whole before it is run, and nothing is written (T-0009)") {
  test::FixtureCopy p("wavkit");
  const auto files = [&] {
    std::map<std::string, std::string> out;
    for (const auto& e : std::filesystem::recursive_directory_iterator(p.path())) {
      if (e.is_regular_file()) out[e.path().string()] = test::read(e.path());
    }
    return out;
  };
  const auto before = files();
  // The later lines need what the earlier ones did.
  const std::string script = "add-group audio \"audio processing\"\nmove dsp audio\npurpose audio.dsp.gain \"scales the frames\"\n";
  const auto shown = edit::preview_edit_script(p.path(), script);
  CHECK_MESSAGE(shown.error.empty(), shown.error);
  CHECK(shown.applied == 3);
  CHECK_MESSAGE(base::contains(shown.preview, "+purpose audio processing"), shown.preview);
  CHECK_MESSAGE(base::contains(shown.preview, "move blocks/dsp -> blocks/audio/dsp"), shown.preview);
  CHECK_MESSAGE(base::contains(shown.preview, "+purpose scales the frames"), shown.preview);
  CHECK(files() == before);
  // It says which line would fail, as running it does.
  const auto bad = edit::preview_edit_script(p.path(), "move dsp stream\nmove nowhere stream\n");
  CHECK(bad.applied == 1);
  CHECK_MESSAGE(bad.error.starts_with("line 2: "), bad.error);
  // A block does not go where a folder stands, also one without a card.
  std::filesystem::create_directories(p / "blocks/stream/dsp");
  const auto taken = edit::preview_edit_script(p.path(), "move dsp stream\n");
  CHECK(taken.applied == 0);
  CHECK_MESSAGE(base::contains(taken.error, "target folder exists"), taken.error);
  CHECK(taken.preview.empty());
  CHECK(files() == before);
}

TEST_CASE("edit: a card typed in the GUI becomes the lines it changes, checked and undone (ADR 0033)") {
  test::FixtureCopy p("wavkit");
  auto card = p / "blocks/stream/ring/block.ksl";
  auto before = test::read(card);
  // Purpose reworded, a guarantee added, est changed; the ports keep their order.
  auto typed = base::replace_all(before, "purpose lock-free single-producer single-consumer ring of audio frames",
                                 "purpose lock-free SPSC ring of audio frames");
  typed = base::replace_all(typed, "est     M", "est     L");
  typed += "inv     capacity() is a power of two\n";
  auto op = edit::op_replace_card(load(p), "stream.ring", typed);
  REQUIRE(op);
  auto preview = edit::preview_edit(p.path(), *op);
  CHECK(base::contains(preview, "+purpose lock-free SPSC ring of audio frames"));
  CHECK(base::contains(preview, "-est     M"));
  CHECK(base::contains(preview, "+inv     capacity() is a power of two"));
  CHECK_FALSE(base::contains(preview, "-in      push"));  // unchanged lines are not touched
  auto a = apply(p, op);
  auto after = test::read(card);
  CHECK(base::contains(after, "est     L"));
  CHECK(after.find("in      push") < after.find("out     pop"));
  no_errors(p);
  REQUIRE(edit::undo_edit(p.path(), a));
  CHECK(test::read(card) == before);

  // Unchanged, broken, another id, or a card that breaks the schema: refused, nothing written.
  CHECK_FALSE(edit::op_replace_card(load(p), "stream.ring", before));
  CHECK_FALSE(edit::op_replace_card(load(p), "stream.ring", "@block stream.ring\npurpose x\nkind wrong_kind\n"));
  auto other = edit::op_replace_card(load(p), "stream.ring", base::replace_all(before, "@block stream.ring", "@block stream.rung"));
  REQUIRE_FALSE(other);
  CHECK(base::contains(other.error().message, "Rename"));
  auto broken = edit::op_replace_card(load(p), "stream.ring", base::replace_all(before, "from=stream.pump:frames", "from=stream.nowhere:frames"));
  REQUIRE(broken);
  CHECK_FALSE(edit::apply_edit(p.path(), *broken));
  CHECK(test::read(card) == before);
}

TEST_CASE("edit: the guarantees of a leaf edited one by one (ADR 0033)") {
  test::FixtureCopy p("wavkit");
  auto card = p / "blocks/stream/ring/block.ksl";
  auto before = test::read(card);
  auto op = edit::op_set_invariants(load(p), "stream.ring",
                                      {"never loses or duplicates frames, including at wraparound", "push and pop never block within 1 us",
                                       "  ", "fill() is always within [0, capacity()]"});
  REQUIRE(op);
  auto preview = edit::preview_edit(p.path(), *op);
  CHECK(base::contains(preview, "-inv     push and pop never block"));
  CHECK(base::contains(preview, "+inv     push and pop never block within 1 us"));
  auto a = apply(p, op);
  auto s = load(p);
  const auto* b = s.find("stream.ring");
  REQUIRE(b != nullptr);
  REQUIRE(b->invs.size() == 3);
  no_errors(p);
  REQUIRE(edit::undo_edit(p.path(), a));
  CHECK(test::read(card) == before);
  CHECK_FALSE(edit::op_set_invariants(load(p), "stream.ring",
                                        {"never loses or duplicates frames, including at wraparound", "push and pop never block",
                                         "fill() is always within [0, capacity()]"}));  // unchanged
  CHECK_FALSE(edit::op_set_invariants(load(p), "stream", {"a group has no guarantees of its own"}));
  // All removed is a change too.
  auto none = edit::op_set_invariants(load(p), "stream.ring", {});
  REQUIRE(none);
  apply(p, none);
  CHECK(load(p).find("stream.ring")->invs.empty());
}

TEST_CASE("edit: rename succeeds while an empty group exists (BUG-03)") {
  test::FixtureCopy p("wavkit");
  apply(p, edit::op_add_block(load(p), "root", "extras", project::BlockKind::Group, "temporary container", ""));
  apply(p, edit::op_add_block(load(p), "extras", "sub", project::BlockKind::Group, "nested group", ""));
  apply(p, edit::op_move(load(p), "extras.sub", "root"));
  // Both extras and sub are now empty groups (E06); renaming sub or an unrelated block must still work.
  apply(p, edit::op_rename(load(p), "sub", "sub_renamed"));
  CHECK(load(p).find("sub_renamed") != nullptr);
  CHECK(load(p).find("sub") == nullptr);
  apply(p, edit::op_rename(load(p), "stream.ring", "fifo"));
  CHECK(load(p).find("stream.fifo") != nullptr);
}

TEST_CASE("edit: preview_edit prints removed lines before added lines (UX-04)") {
  test::FixtureCopy p("wavkit");
  auto op = edit::op_set_purpose(load(p), "stream.ring", "new ring buffer purpose");
  REQUIRE(op);
  auto preview = edit::preview_edit(p.path(), *op);
  auto minus = preview.find("\n-purpose ");
  auto plus = preview.find("\n+purpose ");
  REQUIRE(minus != std::string::npos);
  REQUIRE(plus != std::string::npos);
  CHECK(minus < plus);
}

TEST_CASE("edit: a rename follows the references of a formula, a merge keeps the parts of both apart (ADR 0095)") {
  test::FixtureCopy p("wavkit");
  auto add = [&](const std::string& card, const std::string& lines) {
    auto text = test::read(p / card);
    const auto hist = text.find("\nhist");
    text.insert(hist == std::string::npos ? text.size() : hist + 1, lines);
    test::write(p / card, text);
  };
  test::write(p / "words.ksl", "@words wavkit\ntype order \"the order of the samples\"\ntype gain \"a factor\"\ntype tone \"a sine wave\"\n");
  add("blocks/stream/ring/block.ksl", "part    main\ngive    main.G1 keeps(order)\n");
  add("blocks/dsp/gain/block.ksl", "part    main\ngive    main.G1 computes(gain) rely=\"A1 & stream.ring:main.G1\"\nneed    main.A1 keeps(order) by=stream.ring:main.G1\nproof   main.G1 \"gain: unity\"\n");
  auto a = apply(p, edit::op_rename(load(p), "stream.ring", "buffer"));
  auto gain = test::read(p / "blocks/dsp/gain/block.ksl");
  CHECK(base::contains(gain, "by=stream.buffer:main.G1"));
  CHECK(base::contains(gain, "rely=\"A1 & stream.buffer:main.G1\""));
  REQUIRE(edit::undo_edit(p.path(), a));
  apply(p, edit::op_rename(load(p), "stream", "flow"));
  CHECK(base::contains(test::read(p / "blocks/dsp/gain/block.ksl"), "by=flow.ring:main.G1"));

  apply(p, edit::op_add_block(load(p), "dsp", "tone", project::BlockKind::Leaf, "generate a test tone"));
  add("blocks/dsp/gain/block.ksl", "need    main.A2 computes(tone) by=dsp.tone:main.G1\n");
  add("blocks/dsp/tone/block.ksl", "part    main\ngive    main.G1 computes(tone) rely=A1\nneed    main.A1 computes(gain) by=dsp.gain:main.G1\nproof   main.G1 \"tone: sine\"\n");
  apply(p, edit::op_merge(load(p), "dsp.gain", "dsp.tone"));
  gain = test::read(p / "blocks/dsp/gain/block.ksl");
  CHECK(base::contains(gain, "part    main\n"));
  CHECK(base::contains(gain, "part    tone_main\n"));
  CHECK(base::contains(gain, "give    tone_main.G1 computes(tone) rely=A1"));
  CHECK(base::contains(gain, "need    tone_main.A1 computes(gain) by=main.G1"));  // both are one block now
  CHECK(base::contains(gain, "proof   tone_main.G1 \"tone: sine\""));
  CHECK(base::contains(gain, "give    main.G1 computes(gain)"));
  CHECK(base::contains(gain, "need    main.A2 computes(tone) by=tone_main.G1"));  // the kept block needed the merged one
}

TEST_CASE("edit: the line origin follows the blocks it works with (ADR 0123)") {
  test::FixtureCopy p("wavkit");
  const auto card = p.path() / "blocks/dsp/gain/block.ksl";
  test::write(card, base::replace_all(test::read(card), "fn      process", "origin  shop:login@1 takes=dsp.echo,dsp.lowpass\nfn      process"));
  const auto s = project::load_schema(p.path());
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  const auto line = [&](const Result<edit::EditOp>& op) {
    REQUIRE_MESSAGE(op, (op ? "" : op.error().str()));
    for (const auto& d : op->diff) {
      if (d.op == '+' && d.text.starts_with("origin")) return d.text;
    }
    return std::string();
  };
  CHECK(line(edit::op_rename(*s, "dsp.echo", "delay")) == "origin  shop:login@1 takes=dsp.delay,dsp.lowpass");
  CHECK(line(edit::op_rename(*s, "dsp.lowpass", "low")) == "origin  shop:login@1 takes=dsp.echo,dsp.low");
  for (const char* gone : {"dsp.echo", "dsp.lowpass"}) {
    std::filesystem::remove_all(p.path() / "blocks" / base::replace_all(gone, ".", "/") / "api");
    std::filesystem::remove_all(p.path() / "blocks" / base::replace_all(gone, ".", "/") / "impl");
  }
  CHECK(line(edit::op_remove_block(*s, "dsp.echo")) == "origin  shop:login@1 takes=dsp.lowpass");
}
