#include <doctest/doctest.h>

#include <nlohmann/json.hpp>
#include <string>

#include "kk/agents/notes_agent.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"
#include "kk/test/vault.hpp"

using namespace kk;
using namespace kk::test;
using json = nlohmann::json;

namespace {

agents::ToolCall call(const std::string& name, const json& input) { return {"c1", name, input.dump()}; }

}  // namespace

TEST_CASE("notes agent: the tools read the notes and collect proposed edits, reads see the run's own edits") {
  test::TempDir d{"notes_tools"};
  vault(d);
  auto s = project::load_schema(d.path());
  REQUIRE(s);
  agents::NotesToolHost host(*s, "");
  auto ov = host.call(call("notes_overview", json::object()));
  CHECK(base::contains(ov.content, "topic plan \"План\" (1 inside)"));
  CHECK(base::contains(ov.content, "note plan.start \"Запуск\": Шаг 1: собрать команду. / Бюджет — отдельно."));
  CHECK(base::contains(host.call(call("search_notes", {{"text", "КОМАНДУ"}})).content, "plan.start \"Запуск\": Шаг 1: собрать команду."));
  CHECK(base::contains(host.call(call("search_notes", {{"text", "нет такого"}})).content, "nothing found"));
  // "Бюджет" is a title named in plain words.
  CHECK(base::contains(host.call(call("mentions", {{"note", "plan.start"}})).content, "plan.start names \"Бюджет\" (money) at line 2"));
  CHECK(host.call(call("read_note", {{"note", "plan"}})).is_error);  // a topic

  auto w = host.call(call("write_note", {{"note", "plan.start"}, {"text", "Шаг 1: собрать команду.\n[[Бюджет]] — отдельно."}}));
  CHECK_FALSE(w.is_error);
  CHECK(base::contains(host.call(call("read_note", {{"note", "plan.start"}})).content, "[[Бюджет]] — отдельно.\n"));
  CHECK(base::contains(host.call(call("read_note", {{"note", "plan.start"}})).content, "format: plain text\n"));  // note.txt (ADR 0040)
  auto t = host.call(call("new_topic", {{"title", "Идеи"}}));
  CHECK(base::contains(t.content, "new topic idei"));
  auto n = host.call(call("new_note", {{"topic", "idei"}, {"title", "Реклама"}, {"text", "Листовки"}}));
  CHECK(base::contains(n.content, "new note idei.reklama"));
  CHECK(host.call(call("write_note", {{"note", "idei.reklama"}, {"text", "Листовки и радио"}})).content.find("proposed") == 0);
  CHECK(host.call(call("new_note", {{"topic", "nowhere"}, {"title", "X"}, {"text", ""}})).is_error);
  CHECK(host.call(call("new_note", {{"title", "a [b]"}, {"text", ""}})).is_error);
  CHECK(host.call(call("write_note", {{"note", "nothing"}, {"text", "x"}})).is_error);
  auto f = host.call(call("finish", {{"answer", "Связал запуск с бюджетом."}, {"summary", "ссылка и тема идей"}}));
  CHECK(f.terminal);
  REQUIRE(host.edits().size() == 3);
  CHECK(host.edits()[0].kind == "write");
  CHECK(host.edits()[0].base == "Шаг 1: собрать команду.\nБюджет — отдельно.\n");
  CHECK(host.edits()[2].kind == "note");
  CHECK(host.edits()[2].text == "Листовки и радио\n");  // the later write went into the new note
  CHECK(host.answer() == "Связал запуск с бюджетом.");
  CHECK(test::read(d / "blocks/plan/start/note.txt") == "Шаг 1: собрать команду.\nБюджет — отдельно.\n");  // nothing written
}
