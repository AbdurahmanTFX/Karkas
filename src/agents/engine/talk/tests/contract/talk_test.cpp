// The assistant of the chat (docs/adr/0098) with a scripted model: what it answers itself, what it hands to the steps of the engine, what it is
// not allowed to settle for the human.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/talk.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/models/types.hpp"
#include "kk/project/config.hpp"
#include "kk/project/conversation.hpp"
#include "kk/test/scripted.hpp"
#include "kk/test/support.hpp"
#include "kk/test/vault.hpp"

using namespace kk;
using json = nlohmann::json;
using Strings = std::vector<std::string>;
using Line = project::ConversationLine;

namespace {

struct Rig {
  test::FixtureCopy p{"wavkit"};
  test::ScriptedModel model;
  test::FakeTests tests;
  project::Config cfg = test::test_config();
  Strings progress, said;
  std::unique_ptr<agents::Desk> desk;

  agents::Desk& open() {
    if (!desk) {
      agents::EngineOptions o;
      o.providers = model.factory();
      o.tests = &tests;
      o.progress = [this](const std::string& m) { progress.push_back(m); };
      auto d = agents::Desk::open(p.path(), cfg, o);
      REQUIRE_MESSAGE(d, (d ? "" : d.error().str()));
      desk = std::move(*d);
    }
    return *desk;
  }
  Result<std::string> talk(agents::TalkOptions o) {
    if (!o.said) o.said = [this](const std::string& w) { said.push_back(w); };
    return agents::talk(open(), o);
  }
  Result<std::string> talk(const std::string& message) { return talk(agents::TalkOptions{.message = message}); }
  // What the model got back for its call before request `i`.
  std::string result(std::size_t i) {
    std::string out;
    for (const auto& b : model.calls.at(i).req.messages.back().content) out += b.text;
    return out;
  }
  std::string request(std::size_t i) { return test::ScriptedModel::request_text(model.calls.at(i).req); }
  // Who was asked, one after the other: why a script does not fit.
  std::string asked() {
    std::string out;
    for (const auto& c : model.calls) out += base::truncate_utf8(c.req.system.at(0).text, 70) + "\n";
    return out + base::join(progress, "\n");
  }
  [[nodiscard]] bool has_tickets() const { return std::filesystem::exists(p / ".karkas/tickets/T-0001.ksl"); }
  std::string pending_change() {
    const auto diff = edit::parse_diff("~ @block mix\n+ inv quiet when nothing plays\n");
    REQUIRE(diff);
    const auto c = edit::ChangeStore(p.path()).create("mcp", "it was not said", *diff);
    REQUIRE(c);
    return c->id;
  }
  [[nodiscard]] std::string status(const std::string& id) const { return edit::ChangeStore(p.path()).load(id)->status.value; }
};

models::Response words_and(const std::string& words, const std::string& tool, const json& in) {
  auto r = test::tool_response(tool, in);
  r.content.insert(r.content.begin(), models::ContentBlock::make_text(words));
  return r;
}

Line human(const std::string& text) { return {.kind = Line::Kind::User, .text = text, .mode = "talk"}; }
// What the program says when a change waits.
Line waits(const std::string& id) { return {.kind = Line::Kind::Progress, .text = id + " needs human approval (karkas approve " + id + ")"}; }

std::size_t times(const std::string& text, const std::string& part) {
  std::size_t n = 0;
  for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) ++n;
  return n;
}

}  // namespace

TEST_CASE("talk: a greeting is answered in words, and nothing happens in the project (ADR 0098)") {
  Rig rig;
  rig.model.text("Hello! What are we doing today?");
  const auto cards = test::read(rig.p / "blocks/mix/block.ksl");
  const auto r = rig.talk("hello");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(*r == "Hello! What are we doing today?\n");
  REQUIRE(rig.model.calls.size() == 1);
  const auto& call = rig.model.calls[0];
  CHECK(call.tier == rig.cfg.assistant_tier());
  CHECK(call.req.converses);
  CHECK(base::contains(call.req.system.at(0).text, "You are the assistant of Karkas"));
  CHECK_FALSE(base::contains(call.req.system.at(0).text, "{{"));
  // It knows the project: every block with its purpose, how things stand; the message comes last.
  CHECK(base::contains(rig.request(0), "stream.ring — "));
  CHECK(base::contains(rig.request(0), "nobody asks you to work on it"));
  // Everything once (ADR 0099): the idea, the blocks of the top level, one that all use, one inside a group.
  for (const auto* said : {"CLI audio pipeline: read WAV files", "effect chain applied to frames", "move frames from reader thread to processing", "common types, logging, probes",
                           "single-producer"}) {
    CHECK_MESSAGE(times(rig.request(0), said) == 1, std::string(said));
  }
  CHECK(call.req.messages.back().role == "user");
  CHECK(call.req.messages.back().content.back().text.ends_with("]\n\nhello"));
  CHECK_FALSE(rig.has_tickets());
  CHECK(rig.tests.calls.empty());
  CHECK(rig.tests.checks == 0);
  CHECK(rig.said.empty());
  CHECK(test::read(rig.p / "blocks/mix/block.ksl") == cards);
  CHECK_FALSE(rig.talk("  \n"));
  CHECK(rig.model.calls.size() == 1);
}

TEST_CASE("talk: what the human wants done goes to the agents, the assistant tells the result (ADR 0098)") {
  Rig rig;
  rig.model.then([](const models::Request&) { return words_and("I let the ring be reset.", "kk_task", {{"text", "the ring can be reset: reset() empties it"}, {"block", "stream.ring"}}); });
  rig.model.tool("report", {{"status", "done"}, {"fix", "reset() implemented"}});  // the worker
  rig.model.tool("close", {{"verdict", "done"}});                                   // the orchestrator
  rig.model.text("Done: `reset()` empties the ring (T-0001).");
  const auto r = rig.talk("make the ring resettable");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(*r == "Done: `reset()` empties the ring (T-0001).\n");
  REQUIRE(rig.model.calls.size() == 4);
  CHECK(rig.said == Strings{"I let the ring be reset."});
  const auto ticket = test::read(rig.p / ".karkas/tickets/T-0001.ksl");
  CHECK(base::contains(ticket, "reset() empties it"));
  CHECK(base::contains(ticket, "scope   stream.ring"));
  CHECK(base::contains(ticket, "status  closed"));
  // The worker answers for its ticket, the assistant got what the ticket came to.
  CHECK_FALSE(rig.model.calls[1].req.converses);
  CHECK(base::contains(rig.result(3), "T-0001"));
  CHECK(base::contains(rig.result(3), "closed"));
}

TEST_CASE("talk: a bug goes to the agents with its facts, a ticket goes on with a word of the human (ADR 0098)") {
  Rig rig;
  rig.model.tool("kk_debug", {{"symptom", "the ring drops a frame"}, {"facts", {"only at the wrap", "since yesterday"}}, {"block", "stream.ring"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "the index wraps"}});
  rig.model.tool("kk_ticket_run", {{"id", "T-0001"}, {"note", "it still drops one at 44100"}});
  rig.model.tool("dispatch", {{"block", "stream.ring"}, {"difficulty", "S"}, {"why", "the last frame at 44100"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "both ends"}});
  rig.model.text("Repaired.");
  const auto r = rig.talk("the ring drops a frame at the wrap, and see 44100 too");
  REQUIRE_MESSAGE(r, rig.asked());
  const auto ticket = test::read(rig.p / ".karkas/tickets/T-0001.ksl");
  CHECK(base::contains(ticket, "@ticket T-0001\nkind    bug\n"));
  CHECK(base::contains(ticket, "only at the wrap"));
  CHECK(base::contains(ticket, "since yesterday"));
  CHECK(base::contains(ticket, "human: it still drops one at 44100"));
  CHECK(std::ranges::count(rig.progress, "T-0001: the work goes on") == 1);  // the window has its card by it
}

TEST_CASE("talk: the block the assistant names is where the work begins, no limit the human set (bugs.txt 35)") {
  // T-0007 and T-0012 of a birthday game came back again and again: what they needed lay in the block beside the one the assistant had named.
  Rig rig;
  bool bug = false;
  SUBCASE("a wish") {}
  SUBCASE("a bug") { bug = true; }
  rig.model.tool(bug ? "kk_debug" : "kk_task", {{bug ? "symptom" : "text", "the ring drops a frame when the mix is loud"}, {"block", "stream.ring"}});
  rig.model.tool("report", {{"status", "not_here"}, {"cause", "the mix asks for more than it has"}});  // the worker
  rig.model.tool("report", {{"status", "not_here"}, {"cause", "no block of the stream asks for frames"}});  // the navigator over it
  rig.model.tool("dispatch", {{"block", "mix"}, {"difficulty", "S"}, {"why", "it asks for too much"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "the mix asks for what there is"}});
  rig.model.tool("close", {{"verdict", "done"}});
  rig.model.text("Done.");
  const auto r = rig.talk("a frame is lost when it is loud");
  REQUIRE_MESSAGE(r, rig.asked());
  const auto ticket = test::read(rig.p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(base::contains(ticket, "pick=stream.ring why=\"the work begins here\""), ticket);
  CHECK_FALSE(base::contains(ticket, "the human limited"));
  CHECK_MESSAGE(base::contains(ticket, "pick=mix"), ticket);
  for (std::size_t i = 1; i < rig.model.calls.size(); ++i) CHECK_FALSE_MESSAGE(base::contains(rig.request(i), "the human limited this ticket"), i);
}

TEST_CASE("talk: an agent the human named is not held in the block the assistant guessed either (bugs.txt 35)") {
  Rig rig;
  rig.model.tool("kk_task", {{"text", "the mix is louder"}, {"block", "stream.ring"}, {"agent", "worker"}});
  rig.model.tool("dispatch", {{"block", "mix"}, {"difficulty", "S"}, {"why", "the volume is there"}});
  rig.model.tool("report", {{"status", "done"}, {"fix", "louder"}});
  rig.model.tool("close", {{"verdict", "done"}});
  rig.model.text("Done.");
  REQUIRE_MESSAGE(rig.talk("let the worker make it louder"), rig.asked());
  const auto ticket = test::read(rig.p / ".karkas/tickets/T-0001.ksl");
  CHECK_MESSAGE(base::contains(ticket, "agent   worker"), ticket);
  CHECK_MESSAGE(base::contains(ticket, "pick=mix"), ticket);
}

TEST_CASE("talk: the conversation before the message goes along, by its sides (ADR 0098)") {
  Rig rig;
  rig.model.text("Then we do it with a counter.");
  const auto r = rig.talk({.message = "and how?", .before = {human("could the ring count its drops?"), {.kind = Line::Kind::Result, .text = "Yes, cheaply.", .mode = "talk"}}});
  REQUIRE(r);
  const auto& m = rig.model.calls[0].req.messages;
  REQUIRE(m.size() == 3);
  CHECK(m[0].content.back().text == "could the ring count its drops?");
  CHECK(m[1].role == "assistant");
  CHECK(m[1].content.back().text == "Yes, cheaply.");
  CHECK(m[2].content.back().text.ends_with("and how?"));
}

TEST_CASE("talk: work stays inside the blocks the human selected (ADR 0098)") {
  Rig rig;
  rig.model.tool("kk_task", {{"text", "louder"}, {"block", "mix"}});  // refused: not selected
  rig.model.tool("kk_task", {{"text", "the ring can be reset"}});     // no block named: the selected one
  rig.model.tool("report", {{"status", "done"}, {"fix", "reset() implemented"}});
  rig.model.tool("close", {{"verdict", "done"}});
  rig.model.text("Done.");
  const auto r = rig.talk({.message = "make it resettable", .scope = "stream.ring"});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(rig.request(0), "The human selected the block stream.ring"));
  CHECK_MESSAGE(base::contains(rig.result(1), "the human selected stream.ring"), rig.result(1));
  CHECK(base::contains(test::read(rig.p / ".karkas/tickets/T-0001.ksl"), "scope   stream.ring"));
  CHECK_FALSE(std::filesystem::exists(rig.p / ".karkas/tickets/T-0002.ksl"));
}

TEST_CASE("talk: a message about a ticket comes with the ticket (ADR 0098)") {
  Rig rig;
  REQUIRE(rig.open().tickets.create(project::TicketKind::Feature, "human", "the ring counts its drops", {}));
  rig.model.text("It waits for its first run.");
  REQUIRE(rig.talk({.message = "what about it?", .ticket = "T-0001"}));
  CHECK(base::contains(rig.request(0), "The human writes about the ticket T-0001"));
  CHECK(base::contains(rig.request(0), "the ring counts its drops"));
  CHECK_FALSE(base::contains(test::read(rig.p / ".karkas/tickets/T-0001.ksl"), "what about it?"));
}

TEST_CASE("talk: nothing is approved without words of the human (ADR 0098)") {
  Rig rig;
  const auto id = rig.pending_change();
  rig.model.tool("kk_approve", {{"what", id}});
  rig.model.tool("kk_approve", {{"what", id}, {"words", "yes, take it"}});  // they never wrote that
  rig.model.tool("kk_reject", {{"id", id}, {"words", "e"}});
  rig.model.tool("kk_command", {{"args", {"approve", id}}});
  rig.model.text("It waits for you.");
  agents::TalkOptions o{.message = "what is " + id + "?"};
  o.command = [](const Strings&) { return agents::ToolOutcome{.content = "done"}; };
  REQUIRE(rig.talk(o));
  CHECK(rig.status(id) == "pending");
  for (const std::size_t i : {1U, 2U, 3U}) CHECK_MESSAGE(base::contains(rig.result(i), "the human"), rig.result(i));
  CHECK(base::contains(rig.result(4), "kk_approve"));

  // Said in this conversation, quoted with other marks: that is their word.
  rig.model.tool("kk_approve", {{"what", id}, {"words", "\"Yes  take it.\""}});
  rig.model.text("Approved.");
  REQUIRE(rig.talk({.message = "and now?", .before = {waits(id), human("Fine.\nYes, take it")}}));
  CHECK(rig.status(id) == "approved");
  CHECK(std::ranges::any_of(rig.progress, [&](const std::string& l) { return base::contains(l, "approves " + id) && base::contains(l, "take it"); }));
}

TEST_CASE("talk: what waits for the human is said, whatever the words of the answer are (ADR 0098)") {
  Rig rig;
  const auto old = rig.pending_change();
  std::string fresh;
  agents::TalkOptions o{.message = "propose it, and the top level is fine, approve it"};
  o.command = [&](const Strings&) {
    fresh = rig.pending_change();
    return agents::ToolOutcome{.content = "proposed"};
  };
  rig.model.tool("kk_command", {{"args", {"change", "propose"}}});
  rig.model.tool("kk_approve", {{"what", "L0"}, {"words", "the top level is fine, approve it"}});
  rig.model.text("Something waits for you.");
  const auto r = rig.talk(o);
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto said = [&](const std::string& line) { return std::ranges::count_if(rig.progress, [&](const std::string& l) { return l.starts_with(line); }); };
  CHECK(said(fresh + " needs human approval (karkas approve " + fresh + ")") == 1);
  CHECK(said(old + " needs") == 0);  // it waited before
  CHECK_MESSAGE(said("next: karkas ") == 1, base::join(rig.progress, "\n"));
  // Nothing new waits after a greeting.
  rig.progress.clear();
  rig.model.text("Hello!");
  REQUIRE(rig.talk("hello"));
  CHECK(said("next: ") + said(old) + said(fresh) == 0);
}

TEST_CASE("talk: a part of a word is no word of the human (ADR 0098)") {
  Rig rig;
  const auto id = rig.pending_change();
  rig.model.tool("kk_approve", {{"what", id}, {"words", "да"}});
  rig.model.text("Ждёт вас.");
  REQUIRE(rig.talk("а когда она появилась?"));
  CHECK(rig.status(id) == "pending");
  rig.model.tool("kk_approve", {{"what", id}, {"words", "да"}});
  rig.model.text("Принято.");
  REQUIRE(rig.talk("ну да, бери"));
  CHECK(rig.status(id) == "approved");
}

TEST_CASE("talk: a yes counts for what was there when it was said (ADR 0099)") {
  Rig rig;
  const auto id = rig.pending_change();
  const auto ask = [&](std::vector<Line> before) {
    rig.model.tool("kk_approve", {{"what", id}, {"words", "yes, do it"}});
    rig.model.text("It waits for you.");
    REQUIRE(rig.talk({.message = "how far is it?", .before = std::move(before)}));
    return rig.result(rig.model.calls.size() - 1);
  };
  const auto early = ask({human("yes, do it"), waits(id)});
  CHECK(rig.status(id) == "pending");
  CHECK_MESSAGE(base::contains(early, "before " + id), early);
  CHECK(base::contains(ask({waits("C-0099"), human("yes, do it")}), "before " + id));
  CHECK(rig.status(id) == "pending");
  ask({human("yes, do it"), waits(id), human("yes, do it")});
  CHECK(rig.status(id) == "approved");
  // The design of the top level can wait more than once: a yes to the first is none to the second.
  const Line design{.kind = Line::Kind::Progress, .text = "next: karkas approve L0"};
  rig.model.tool("kk_approve", {{"what", "L0"}, {"words", "yes, do it"}});
  rig.model.text("It waits for you.");
  REQUIRE(rig.talk({.message = "how far is it?", .before = {design, human("yes, do it"), design}}));
  CHECK_MESSAGE(base::contains(rig.result(rig.model.calls.size() - 1), "before L0"), rig.result(rig.model.calls.size() - 1));
}

TEST_CASE("talk: a command is settled by words of now, not by those of long ago (ADR 0099)") {
  Rig rig;
  std::vector<Strings> ran;
  agents::TalkOptions o{.message = "wavkit", .before = {human("publish it on the Hub"), {.kind = Line::Kind::Result, .text = "Under which name?", .mode = "talk"}}};
  o.command = [&](const Strings& args) {
    ran.push_back(args);
    return agents::ToolOutcome{.content = "done"};
  };
  const auto publish = [&] {
    rig.model.tool("kk_command", {{"args", {"hub", "publish"}}, {"words", "publish it on the Hub"}});
    rig.model.text("ok");
    REQUIRE(rig.talk(o));
  };
  publish();
  CHECK(ran.size() == 1);
  o.before.push_back(human("wavkit"));
  o.message = "and what else is new?";
  publish();
  CHECK(ran.size() == 1);
  CHECK_MESSAGE(base::contains(rig.result(3), "for the human to decide"), rig.result(3));
}

TEST_CASE("talk: a yes to one change is no yes to another (ADR 0098)") {
  Rig rig;
  const auto first = rig.pending_change();
  const auto second = rig.pending_change();
  rig.model.tool("kk_approve", {{"what", second}, {"words", "I approve"}});  // the words before the name of the first
  rig.model.tool("kk_approve", {{"what", "L0"}, {"words", "I approve " + first}});
  rig.model.tool("kk_reject", {{"id", second}, {"words", "approve " + first}});
  rig.model.text("It waits for you.");
  REQUIRE(rig.talk({.message = "and the other one?", .before = {human("I approve " + first)}}));
  CHECK(rig.status(second) == "pending");
  CHECK_FALSE(base::contains(base::join(rig.progress, "\n"), "approves "));
  for (const std::size_t i : {1U, 2U, 3U}) CHECK_MESSAGE(base::contains(rig.result(i), "about " + first), rig.result(i));
  // Both are named, both are meant.
  rig.model.tool("kk_approve", {{"what", second}, {"words", "take " + first}});
  rig.model.text("Approved.");
  REQUIRE(rig.talk("take " + first + " and " + second));
  CHECK(rig.status(second) == "approved");
  // What is written cannot be rejected any more.
  rig.model.tool("kk_reject", {{"id", second}, {"words", "no, reject " + second}});
  rig.model.text("It is in the cards already.");
  REQUIRE(rig.talk("no, reject " + second));
  CHECK(rig.status(second) == "approved");
  CHECK_MESSAGE(base::contains(rig.result(7), second + " is approved"), rig.result(7));
}

TEST_CASE("talk: the button under a change is the yes of the human, the program approves and the assistant goes on (ADR 0098)") {
  Rig rig;
  const auto id = rig.pending_change();
  rig.model.text("The card is written.");
  const auto r = rig.talk({.message = "I approve " + id, .approve = id});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(rig.status(id) == "approved");
  CHECK(base::contains(rig.request(0), "The human approved " + id + " with this message, it is done:\n" + id + " approved: 1 card(s) written"));
  CHECK(base::contains(rig.request(0), "karkas expand mix"));  // what comes next, as the step says it
  const auto said = [&](const std::string& line) { return std::ranges::count_if(rig.progress, [&](const std::string& l) { return l.starts_with(line); }); };
  CHECK(said(id + " approved: 1 card(s) written") == 1);
  CHECK_MESSAGE(said("next: karkas expand mix") == 1, base::join(rig.progress, "\n"));  // its button is there also when the assistant starts nothing

  // What cannot be approved is said at once, no AI is asked about it.
  const auto again = rig.talk({.message = "I approve " + id, .approve = id});
  REQUIRE_FALSE(again);
  CHECK_MESSAGE(base::contains(again.error().message, id + " is approved"), again.error().message);
  CHECK(rig.model.calls.size() == 1);
}

TEST_CASE("talk: what became of a change since is told with the message (ADR 0098)") {
  Rig rig;
  const auto decided = rig.pending_change();
  const auto open = rig.pending_change();
  REQUIRE(edit::ChangeStore(rig.p.path()).set_status(decided, "rejected"));  // in the side bar
  rig.model.text("Why not?");
  REQUIRE(rig.talk("I did not like it"));
  CHECK(base::contains(rig.request(0), decided + " was rejected: it was not said"));
  CHECK_FALSE(base::contains(rig.request(0), open + " was"));  // it waits, as the state says
}

TEST_CASE("talk: with Auto the assistant needs no words to approve (ADR 0098)") {
  Rig rig;
  rig.cfg.auto_approve = true;
  const auto id = rig.pending_change();
  rig.model.tool("kk_approve", {{"what", id}});
  rig.model.text("In place.");
  REQUIRE(rig.talk("go on"));
  CHECK(rig.status(id) == "approved");
  CHECK(base::contains(rig.model.calls[0].req.system.at(0).text, "switched on Auto"));
}

TEST_CASE("talk: the other commands of the chat run as they are, what settles something needs the human's words (ADR 0098)") {
  Rig rig;
  std::vector<Strings> ran;
  agents::TalkOptions o{.message = "what did it cost? and publish the project on the Hub"};
  o.command = [&](const Strings& args) {
    ran.push_back(args);
    return agents::ToolOutcome{.content = "$0.42"};
  };
  rig.model.tool("kk_command", {{"args", {"cost", "--by", "ticket"}}});
  rig.model.tool("kk_command", {{"args", {"karkas", "/ticket", "list"}}});
  rig.model.tool("kk_command", {{"args", {"task", "anything"}}});
  rig.model.tool("kk_command", {{"args", {"ticket", "run", "T-0001"}}});
  rig.model.tool("kk_command", {{"args", {"bench"}}});
  rig.model.tool("kk_command", {{"args", {"cost", "--project", "/elsewhere"}}});
  rig.model.tool("kk_command", {{"args", {"hub", "publish"}}});
  rig.model.tool("kk_command", {{"args", {"hub", "publish"}}, {"words", "publish the project on the Hub"}});
  rig.model.tool("kk_command", {{"args", {"hub", "members"}}});
  rig.model.tool("kk_command", {{"args", json::array()}});
  rig.model.text("42 cents.");
  REQUIRE(rig.talk(o));
  CHECK(ran == std::vector<Strings>{{"cost", "--by", "ticket"}, {"ticket", "list"}, {"hub", "publish"}, {"hub", "members"}});
  CHECK(base::contains(rig.result(1), "$0.42"));
  CHECK(base::contains(rig.result(3), "kk_task"));
  CHECK(base::contains(rig.result(4), "kk_ticket_run"));
  CHECK(base::contains(rig.result(5), "cost"));  // names what there is
  CHECK(base::contains(rig.result(6), "the project is this one"));
  CHECK(base::contains(rig.result(7), "for the human to decide"));
  CHECK_FALSE(rig.has_tickets());
  // Without an application that runs commands there is no such tool.
  rig.model.text("ok");
  REQUIRE(rig.talk("hello"));
  for (const auto& t : rig.model.calls.back().req.tools) CHECK(t.name != "kk_command");
}

TEST_CASE("talk: a command that sets many agents to work needs the human's words (ADR 0098)") {
  Rig rig;
  std::vector<Strings> ran;
  agents::TalkOptions o{.message = "how do the tickets stand? and do run the ready ones"};
  o.command = [&](const Strings& args) {
    ran.push_back(args);
    return agents::ToolOutcome{.content = "done"};
  };
  const std::vector<Strings> many = {{"ticket", "run-ready"}, {"spec", "mark", "mix"}, {"spec", "link"}, {"spec", "prove", "mix"}};
  for (const auto& args : many) rig.model.tool("kk_command", {{"args", args}});
  rig.model.tool("kk_command", {{"args", {"ticket", "ready"}}});
  rig.model.tool("kk_command", {{"args", {"spec", "search", "a queue"}}});
  rig.model.tool("kk_command", {{"args", many[0]}, {"words", "do run the ready ones"}});
  rig.model.text("They ran.");
  REQUIRE(rig.talk(o));
  for (std::size_t i = 0; i < many.size(); ++i) CHECK_MESSAGE(base::contains(rig.result(i + 1), "for the human to decide"), base::join(many[i], " "));
  CHECK(ran == std::vector<Strings>{{"ticket", "ready"}, {"spec", "search", "a queue"}, {"ticket", "run-ready"}});
}

TEST_CASE("talk: it reads the project and uses the tools the application lends (ADR 0098)") {
  Rig rig;
  agents::TalkOptions o{.message = "how does the ring work?"};
  o.tools = {{"kk_view", "View of a block.", R"({"type":"object"})"}, {"kk_task", "another one", R"({"type":"object"})"}};
  Strings used;
  o.use = [&](const agents::ToolCall& c) {
    used.push_back(c.name + " " + c.input_json);
    return agents::ToolOutcome{.content = "the card of the ring"};
  };
  rig.model.tool("kk_view", {{"block", "stream.ring"}});
  rig.model.tool("read_file", {{"path", "blocks/stream/ring/impl/ring.cpp"}});
  rig.model.tool("write_file", {{"path", "blocks/stream/ring/impl/ring.cpp"}, {"content", "gone"}});
  rig.model.tool("read_file", "no object");
  rig.model.text("With two indices.");
  const auto code = test::read(rig.p / "blocks/stream/ring/impl/ring.cpp");
  REQUIRE(rig.talk(o));
  CHECK(used == Strings{R"(kk_view {"block":"stream.ring"})"});
  CHECK(base::contains(rig.result(1), "the card of the ring"));
  CHECK(base::contains(rig.result(2), base::trim(code.substr(0, 60))));
  CHECK(base::contains(rig.result(3), "unknown tool write_file"));
  CHECK(base::contains(rig.result(4), "no JSON object"));
  CHECK(test::read(rig.p / "blocks/stream/ring/impl/ring.cpp") == code);
  Strings names;
  for (const auto& t : rig.model.calls[0].req.tools) {
    names.push_back(t.name);
    CHECK_MESSAGE(json::accept(t.input_schema_json), t.name);
  }
  for (const char* n : {"kk_task", "kk_debug", "kk_ticket_run", "kk_design", "kk_expand", "kk_implement", "kk_approve", "kk_reject", "read_file", "list_dir", "grep", "kk_view"}) {
    CHECK_MESSAGE(std::ranges::count(names, n) == 1, n);
  }
  // The human sees what is looked at while it takes time.
  CHECK(std::ranges::find(rig.progress, "kk_view stream.ring") != rig.progress.end());
}

TEST_CASE("talk: a stop ends the answer too (ADR 0098)") {
  Rig rig;
  agents::TalkOptions o{.message = "check everything"};
  o.tools = {{"kk_check", "Checks.", R"({"type":"object"})"}};
  o.use = [](const agents::ToolCall&) {
    base::request_cancel();
    return agents::ToolOutcome{.content = "stopped", .is_error = true};
  };
  rig.model.tool("kk_check", json::object());
  rig.model.text("never asked for");
  const auto r = rig.talk(o);
  base::reset_cancel();
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "cancelled");
  CHECK(rig.model.calls.size() == 1);
}

TEST_CASE("talk: an AI that does not answer is said, with its reason (ADR 0098)") {
  Rig rig;  // the script is empty: the call fails
  const auto r = rig.talk("hello");
  REQUIRE_FALSE(r);
  CHECK(r.error().code == "talk");
  CHECK_MESSAGE(base::contains(r.error().message, "script exhausted"), r.error().message);
  rig.cfg.max_steps_assistant = 2;
  rig.desk.reset();
  rig.model.tool("list_dir", {{"path", "."}});
  rig.model.tool("list_dir", {{"path", "."}});
  const auto lost = rig.talk("look around");
  REQUIRE_FALSE(lost);
  CHECK_MESSAGE(base::contains(lost.error().message, "max_steps"), lost.error().message);
}

TEST_CASE("talk: a project without blocks is talked over, its design starts when the human says so (ADR 0098)") {
  test::TempDir d{"talk_new"};
  test::write(d / "project.ksl", "@project site\nlang html css javascript\n");
  test::ScriptedModel model;
  test::FakeTests tests;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  auto desk = agents::Desk::open(d.path(), test::test_config(), o);
  REQUIRE(desk);
  model.text("For whom is it?");
  const auto r = agents::talk(**desk, {.message = "I want a page about pigs"});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(test::ScriptedModel::request_text(model.calls[0].req), "The project has no blocks yet"));
  CHECK(model.calls.size() == 1);  // no architect
}

TEST_CASE("talk: in a notes project the notes assistant answers and knows the conversation (ADR 0098)") {
  test::TempDir d{"talk_notes"};
  test::vault(d);
  test::ScriptedModel model;
  test::FakeTests tests;
  std::vector<std::string> progress;
  agents::EngineOptions o;
  o.providers = model.factory();
  o.tests = &tests;
  o.progress = [&progress](const std::string& line) { progress.push_back(line); };
  auto desk = agents::Desk::open(d.path(), test::test_config(), o);
  REQUIRE(desk);
  model.text("Привет!");
  const auto hello = agents::talk(**desk, {.message = "привет"});
  REQUIRE_MESSAGE(hello, (hello ? "" : hello.error().str()));
  CHECK(*hello == "Привет!\n");  // words are an answer here too, without a tool
  REQUIRE(model.calls.size() == 1);
  REQUIRE(progress.size() == 1);  // which AI it was and what it took is no part of the answer
  CHECK_MESSAGE(base::contains(progress[0], " · 1 step · $"), progress[0]);
  model.calls.clear();
  model.tool("finish", {{"answer", "Да, про бюджет."}, {"summary", ""}});
  const auto r = agents::talk(**desk, {.message = "а кроме неё?", .scope = "plan.start", .before = {human("какие есть заметки?"), {.kind = Line::Kind::Result, .text = "Запуск.", .mode = "talk"}}});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(*r == "Да, про бюджет.\n");
  const auto sent = test::ScriptedModel::request_text(model.calls[0].req);
  CHECK(base::contains(sent, "assistant of a notes project"));
  CHECK(base::contains(sent, "какие есть заметки?"));
  CHECK(base::contains(sent, "Запуск."));

  // What it proposes is said by the program, the answer stays its own words.
  model.calls.clear();
  progress.clear();
  model.tool("new_note", {{"title", "Офис"}, {"text", "Аренда."}});
  model.text("Предложил заметку про офис.");
  const auto proposed = agents::talk(**desk, {.message = "заведи заметку про офис"});
  REQUIRE_MESSAGE(proposed, (proposed ? "" : proposed.error().str()));
  CHECK(*proposed == "Предложил заметку про офис.\n");
  REQUIRE(progress.size() == 3);
  CHECK_MESSAGE(base::contains(progress[0], " · 2 steps · $"), progress[0]);
  CHECK(progress[1] == "proposal N-0001: 1 edit (+ ofis)");
  CHECK(base::contains(progress[2], "karkas proposal approve N-0001"));
  // And remembered.
  model.calls.clear();
  model.text("Ждёт вашего решения.");
  REQUIRE(agents::talk(**desk, {.message = "и что с ней?", .before = {human("заведи заметку про офис"), {.kind = Line::Kind::Progress, .text = progress[1]}, {.kind = Line::Kind::Result, .text = *proposed, .mode = "talk"}}}));
  CHECK(base::contains(test::ScriptedModel::request_text(model.calls[0].req), "[Karkas: proposal N-0001: 1 edit (+ ofis)]"));
}
