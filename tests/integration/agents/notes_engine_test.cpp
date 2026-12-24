// Agents for notes (docs/adr/0039): the assistant reads the notes and proposes edits; the human approves
// or rejects them. A scripted model stands in for the model (no network, no money).
#include <doctest/doctest.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "kk/agents/engine.hpp"
#include "kk/agents/notes_agent.hpp"
#include "kk/base/text.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"
#include "kk/test/vault.hpp"
#include "kk/test/scripted.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

namespace {

struct Rig {
  test::TempDir d{"notes_agent"};
  test::ScriptedModel model;
  test::FakeTests tests;
  std::unique_ptr<agents::Engine> engine;
  explicit Rig(bool auto_approve = false) {
    vault(d);
    auto cfg = test::test_config();
    cfg.auto_approve = auto_approve;
    agents::EngineOptions o;
    o.providers = model.factory();
    o.tests = &tests;
    auto e = agents::Engine::create(d.path(), cfg, o);
    REQUIRE_MESSAGE(e, (e ? "" : e.error().str()));
    engine = std::move(*e);
  }
  std::string request(std::size_t i) { return test::ScriptedModel::request_text(model.calls.at(i).req); }
  // The text of the tool result the model got last in request i.
  std::string tool_result(std::size_t i) {
    auto t = request(i);
    return t;
  }
};

}  // namespace

TEST_CASE("notes agent: a request becomes an answer and a proposal, nothing is written until it is approved") {
  Rig rig;
  rig.model.tool("search_notes", {{"text", "бюджет"}});
  rig.model.tool("read_note", {{"note", "plan.start"}});
  rig.model.tool("write_note", {{"note", "plan.start"}, {"text", "Шаг 1: собрать команду.\n[[Бюджет]] — отдельно.\nШаг 2: офис.\n"}});
  rig.model.tool("new_note", {{"topic", "plan"}, {"title", "Офис"}, {"text", "Аренда, см. [[Бюджет]]."}});
  rig.model.tool("finish", {{"answer", "Добавил шаг 2 и заметку про офис."}, {"summary", "шаг 2 и офис"}});
  auto r = rig.engine->notes("допиши план: нужен офис", "plan.start");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(base::contains(*r, "Добавил шаг 2 и заметку про офис."));
  CHECK(base::contains(*r, "proposal N-0001: шаг 2 и офис (~ plan.start, + plan.ofis)"));
  CHECK(base::contains(*r, "karkas proposal approve N-0001"));
  REQUIRE(rig.model.calls.size() == 5);
  auto first = rig.request(0);
  CHECK(base::contains(first, "assistant of a notes project"));  // the role's prompt
  CHECK(base::contains(first, "note money \"Бюджет\": 100 000 на старт."));  // the overview
  CHECK(base::contains(first, "Request of the human: допиши план: нужен офис"));
  CHECK(base::contains(first, "The request is about the note plan.start \"Запуск\""));
  CHECK(base::contains(rig.request(2), "Шаг 1: собрать команду."));  // read_note's text reached the model
  // Proposed, not written.
  CHECK(test::read(rig.d / "blocks/plan/start/note.txt") == "Шаг 1: собрать команду.\nБюджет — отдельно.\n");
  CHECK_FALSE(std::filesystem::exists(rig.d / "blocks/plan/ofis"));
  agents::NotesProposalStore store(rig.d.path());
  auto p = store.get("N-0001");
  REQUIRE(p);
  CHECK(p->status == "pending");
  CHECK(p->scope == "plan.start");
  auto preview = agents::notes_proposal_preview(rig.d.path(), *p);
  CHECK(base::contains(preview, "~~~ plan.start \"Запуск\"\n Шаг 1: собрать команду.\n-Бюджет — отдельно.\n+[[Бюджет]] — отдельно.\n+Шаг 2: офис.\n"));
  CHECK(base::contains(preview, "+++ new note plan.ofis \"Офис\" in plan\n+Аренда, см. [[Бюджет]].\n"));
  CHECK_FALSE(base::contains(preview, "[[Бюджет]].\n+\n"));  // no empty line for the text's last line break

  auto ok = agents::approve_notes_proposal(rig.d.path(), "N-0001");
  REQUIRE_MESSAGE(ok, (ok ? "" : ok.error().message));
  CHECK(test::read(rig.d / "blocks/plan/start/note.txt") == "Шаг 1: собрать команду.\n[[Бюджет]] — отдельно.\nШаг 2: офис.\n");
  CHECK(test::read(rig.d / "blocks/plan/ofis/note.md") == "Аренда, см. [[Бюджет]].\n");  // a new note is Markdown (ADR 0040)
  auto s = project::load_schema(rig.d.path());
  REQUIRE(s);
  REQUIRE(s->find("plan.ofis") != nullptr);
  CHECK(s->find("plan.ofis")->purpose.value == "Офис");
  int refs = 0;
  for (const auto& l : s->links()) refs += l.kind == project::LinkKind::Ref && l.dst_block == "money" ? 1 : 0;
  CHECK(refs == 2);
  CHECK(store.get("N-0001")->status == "approved");
  CHECK_FALSE(agents::approve_notes_proposal(rig.d.path(), "N-0001"));  // once
}

TEST_CASE("notes agent: a note changed since the proposal refuses it whole, a rejected one writes nothing") {
  Rig rig;
  rig.model.tool("write_note", {{"note", "money"}, {"text", "200 000 на старт.\n"}});
  rig.model.tool("new_topic", {{"title", "Риски"}});
  rig.model.tool("finish", {{"answer", "Поднял бюджет."}, {"summary", "бюджет"}});
  REQUIRE(rig.engine->notes("подними бюджет"));
  test::write(rig.d / "blocks/money/note.txt", "150 000 на старт.\n");  // the human edited it meanwhile
  auto r = agents::approve_notes_proposal(rig.d.path(), "N-0001");
  REQUIRE_FALSE(r);
  CHECK(base::contains(r.error().message, "money changed since the proposal"));
  CHECK_FALSE(std::filesystem::exists(rig.d / "blocks/riski"));  // nothing of it
  CHECK(base::contains(agents::notes_proposal_preview(rig.d.path(), *agents::NotesProposalStore(rig.d.path()).get("N-0001")),
                       "(changed since the proposal)"));
  REQUIRE(agents::reject_notes_proposal(rig.d.path(), "N-0001"));
  CHECK(agents::NotesProposalStore(rig.d.path()).get("N-0001")->status == "rejected");
  CHECK(test::read(rig.d / "blocks/money/note.txt") == "150 000 на старт.\n");
}

TEST_CASE("notes agent: a question gets an answer and no proposal, auto applies one at once, task goes to the assistant") {
  {
    Rig rig;
    rig.model.tool("read_note", {{"note", "money"}});
    rig.model.tool("finish", {{"answer", "На старт 100 000."}});
    auto r = rig.engine->notes("сколько денег на старт?");
    REQUIRE(r);
    CHECK(base::contains(*r, "На старт 100 000."));
    CHECK_FALSE(base::contains(*r, "proposal"));
    CHECK(agents::NotesProposalStore(rig.d.path()).list()->empty());
  }
  {
    Rig rig(/*auto_approve=*/true);
    rig.model.tool("new_note", {{"title", "Команда"}, {"text", "Ищем двух людей."}});
    rig.model.tool("finish", {{"answer", "Завёл заметку."}, {"summary", "команда"}});
    auto r = rig.engine->task("заведи заметку про команду");  // a notes project: the assistant, not a ticket
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    CHECK(base::contains(*r, "auto: approved N-0001"));
    CHECK(test::read(rig.d / "blocks/komanda/note.md") == "Ищем двух людей.\n");
    CHECK_FALSE(std::filesystem::exists(rig.d / ".karkas/tickets/T-0001.ksl"));
  }
  {
    Rig rig;
    CHECK_FALSE(rig.engine->notes("что-то", "nowhere"));  // an unknown scope, before any model call
    CHECK(rig.model.calls.empty());
  }
  CHECK(agents::proposals_in("see N-0002 and N-0002, C-0001, xN-0003") == std::vector<std::string>{"N-0002"});
  CHECK(agents::text_diff("a\nb\n", "a\nc\n") == " a\n-b\n+c\n");
}
