#include <doctest/doctest.h>

#include <chrono>
#include <nlohmann/json.hpp>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/guarantees/search.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using namespace kk::guarantees;
using base::contains;
using test::claim;

namespace {

const project::Words& words() {
  static const auto w = test::toy_words(R"(
    type data
    type message is=data
    type error_message is=message
    type user is=data
    type cli_option is=data
    type command_line is=data
    type man_page is=data
    type long_help is=data
    type block is=data
    type frame is=data
    type frame_header of=frame
    type frame_body of=frame
    type checksum is=data
    type table is=data
    cond multithread
    cond invalid_option
    cond valid_option not=invalid_option
    area format
    area codec
    rule C1 on=add,change parses(cli_option, command_line) => displays(cli_option, long_help) documents(cli_option, man_page)
  )");
  return w;
}

Subject subject(const std::string& id, const std::vector<std::string>& gives, const std::vector<std::string>& needs = {}, std::vector<std::string> defines = {}) {
  Subject s;
  s.id = id;
  s.block = id.substr(0, id.find(':'));
  s.state = "carded";
  s.defines = std::move(defines);
  int n = 0;
  for (const auto& g : gives) s.gives.push_back({"G" + std::to_string(++n), claim(g), false, "code"});
  n = 0;
  for (const auto& a : needs) s.needs.push_back({"A" + std::to_string(++n), claim(a), {}});
  return s;
}
Task task(std::string_view line) {
  auto t = parse_task(line);
  REQUIRE(t);
  return *t;
}

std::string id(const std::vector<Subject>& s, const Row& r) { return s[r.subject].id; }
std::vector<std::vector<std::string>> homes(const SearchResult& r, const std::vector<Subject>& s) {
  std::vector<std::vector<std::string>> out;
  for (const auto& h : r.homes) {
    out.emplace_back();
    for (const auto i : h) out.back().push_back(s[i].id);
  }
  return out;
}
using Sets = std::vector<std::vector<std::string>>;

}  // namespace

TEST_CASE("search: places are ranges, equal scores share them") {
  const std::vector<Subject> s = {subject("z:a", {"verifies(block)"}), subject("b:a", {"verifies(data)", "builds(table)"}), subject("c:a", {"verifies(block)"}), subject("d:a", {"builds(table)"})};
  const auto r = search(words(), s, task("verifies(block)"));
  REQUIRE(r.rows.size() == 3);
  CHECK(id(s, r.rows[0]) == "c:a");
  CHECK(id(s, r.rows[1]) == "z:a");
  CHECK(r.rows[0].first == 1);
  CHECK(r.rows[0].last == 2);
  CHECK(r.rows[1].first == 1);
  CHECK(r.rows[2].first == 3);
  CHECK(r.rows[0].level == "exact");
  CHECK(r.rows[2].level == "plugin");
  CHECK(r.rows[2].score == doctest::Approx(0.9));
}

TEST_CASE("search: the smallest homes cover every need, none holds another") {
  const std::vector<Subject> s = {subject("a:p", {"verifies(block)"}), subject("b:p", {"builds(table)"}), subject("c:p", {"verifies(block)", "builds(table)"}), subject("d:p", {"builds(table)"})};
  const auto r = search(words(), s, task("verifies(block); builds(table)"));
  CHECK(homes(r, s) == Sets{{"c:p"}, {"a:p", "b:p"}, {"a:p", "d:p"}});
  CHECK(r.uncovered.empty());
  const auto none = search(words(), s, task("verifies(block); builds(checksum)"));
  CHECK(none.homes.empty());
  REQUIRE(none.uncovered.size() == 1);
  CHECK(none.uncovered[0].str() == "builds(checksum)");
  CHECK(base::contains(to_text(none, s), "nobody gives: builds(checksum)"));
}

TEST_CASE("search: a whole is covered by those who cover each of its parts") {
  const std::vector<Subject> s = {subject("head:p", {"verifies(frame_header)"}), subject("body:p", {"verifies(frame_body)"}), subject("other:p", {"builds(table)"})};
  const auto r = search(words(), s, task("verifies(frame)"));
  REQUIRE(r.rows.size() == 2);
  CHECK(r.rows[0].level == "partial");
  CHECK(r.rows[0].score == doctest::Approx(0.6));
  CHECK(homes(r, s) == Sets{{"body:p", "head:p"}});
}

TEST_CASE("search: a guarantee for another situation is shown with its condition, a contradicting one is left out") {
  const std::vector<Subject> s = {subject("a:p", {"reports(error_message, user) @invalid_option"}), subject("b:p", {"reports(message, user) @valid_option"})};
  auto r = search(words(), s, task("reports(error_message, user)"));
  REQUIRE(r.rows.size() == 2);
  CHECK(r.rows[0].level == "guarded");
  CHECK(r.rows[0].score == doctest::Approx(0.5));
  CHECK(r.rows[1].score == doctest::Approx(0.45));
  CHECK(r.rows[0].hits[0].guard.foreign == std::vector<std::string>{"invalid_option"});
  CHECK(homes(r, s) == Sets{{"a:p"}, {"b:p"}});
  auto t = task("reports(error_message, user)");
  t.context = {"invalid_option"};
  r = search(words(), s, t);
  REQUIRE(r.rows.size() == 1);
  CHECK(r.rows[0].level == "exact");
  CHECK(r.rows[0].score == doctest::Approx(1.1));  // the condition holds: a little more than a claim without one
}

TEST_CASE("search: who defines what must stay is left out and named") {
  const std::vector<Subject> s = {subject("spec:p", {"verifies(block)"}, {}, {"format"}), subject("code:p", {"verifies(block)"})};
  auto t = task("change: verifies(block)");
  t.preserve = {"format"};
  const auto r = search(words(), s, t);
  REQUIRE(r.rows.size() == 1);
  CHECK(id(s, r.rows[0]) == "code:p");
  REQUIRE(r.dropped.size() == 1);
  CHECK(r.dropped[0].subject == "spec:p");
  CHECK(r.dropped[0].reason == "preserve.defines: format");
}

TEST_CASE("search: the rules of the project ask for what comes with a task, at half the weight and without a say in the homes") {
  const std::vector<Subject> s = {subject("args:p", {"parses(cli_option, command_line)"}), subject("help:p", {"displays(cli_option, long_help)"}), subject("man:p", {"documents(cli_option, man_page)"})};
  auto r = search(words(), s, task("add: parses(cli_option, command_line)"));
  REQUIRE(r.rows.size() == 3);
  CHECK(id(s, r.rows[0]) == "args:p");
  CHECK(r.rows[1].level == "conv");
  CHECK(r.rows[1].score == doctest::Approx(0.5));
  CHECK(r.rows[1].first == 2);
  CHECK(r.rows[1].last == 3);
  CHECK(homes(r, s) == Sets{{"args:p"}});
  REQUIRE(r.rules.size() == 1);
  CHECK(r.rules[0].added.size() == 2);
  r = search(words(), s, task("repair: parses(cli_option, command_line)"));  // a rule of new options
  CHECK(r.rows.size() == 1);
}

TEST_CASE("search: what the found one rests on comes with it") {
  std::vector<Subject> s = {subject("dec:p", {"decodes(block)"}, {"verifies(block)", "builds(table)", "verifies(checksum)"}), subject("chk:p", {"verifies(data)"}), subject("tab:p", {"builds(table)"})};
  auto t = task("decodes(block)");
  auto r = search(words(), s, t);
  REQUIRE(r.closure.size() == 1);  // the table and the checksum are not what the task is about
  CHECK(r.closure[0].subject == "chk:p");
  CHECK(r.closure[0].to == "dec:p");
  CHECK(r.closure[0].via == "G1");
  t.given = {claim("verifies(block)")};
  CHECK(search(words(), s, t).closure.empty());
  s.push_back(subject("another:p", {"verifies(block)"}));
  t.given.clear();
  CHECK(search(words(), s, t).closure[0].subject == "another:p");  // the first by name
  s[0].needs[0].met_by = {"chk:p"};
  CHECK(search(words(), s, t).closure[0].subject == "chk:p");  // the one its code really calls
}

TEST_CASE("search: the best claim of a subject counts, a requirement before an inner one, a tested one before a read one") {
  std::vector<Subject> s = {subject("a:p", {"verifies(block)", "verifies(block)", "verifies(block)"})};
  s[0].gives[0].inner = true;
  s[0].gives[2].trust = "test";
  const auto r = search(words(), s, task("verifies(block)"));
  CHECK(r.rows[0].hits[0].via.id == "G3");
  CHECK(r.rows[0].trust == "test");
}

TEST_CASE("search: the answer as text is short, as JSON has the fields of karkas.spec.search/1") {
  const std::vector<Subject> s = {subject("cli.args:p", {"parses(cli_option, command_line)"}), subject("cli.help:p", {"displays(cli_option, long_help) @multithread"}, {}, {"codec"})};
  auto t = task("parses(cli_option, command_line)");
  t.id = "H01";
  const auto r = search(words(), s, t);
  const auto text = to_text(r, s);
  CHECK(text ==
        "H01 add | need: parses(cli_option,command_line)\n"
        "+C1: displays(cli_option,long_help); documents(cli_option,man_page)\n"
        "(names below are under cli)\n"
        "1    args:p  exact   1.00 code  parses(cli_option,command_line)=G1\n"
        "2    help:p  conv    0.25 code  displays(cli_option,long_help)=G1 only when multithread\n"
        "homes: [args:p]\n");
  const auto j = to_json(r, s);
  CHECK(j["schema"] == "karkas.spec.search/1");
  CHECK(j["ranking"][0]["rank"] == nlohmann::json::array({1, 1}));
  CHECK(j["ranking"][1]["hits"][0]["conv"] == true);
  CHECK(j["ranking"][1]["hits"][0]["guard"][0] == "multithread");
  CHECK(j["minimal_homes"] == nlohmann::json::array({nlohmann::json::array({"cli.args:p"})}));
  CHECK(j["stats"]["cards"] == 2);
}

TEST_CASE("search: an answer without anything found has every field too, each an empty list") {
  const std::vector<Subject> none;
  const auto j = to_json(search(words(), none, task("verifies(block)")), none);
  for (const char* field : {"ranking", "minimal_homes", "closure", "dropped", "conventions_applied"}) {
    CAPTURE(field);
    REQUIRE(j.contains(field));
    CHECK(j[field] == nlohmann::json::array());
  }
  CHECK(j["uncovered"] == nlohmann::json::array({"verifies(block)"}));
}

TEST_CASE("search: the profile of the first experiment") {
  auto t = task("verifies(block)");
  t.exclude = {"format"};
  const std::vector<Subject> s = {subject("a:p", {"verifies(block)"}, {}, {"codec", "format"}), subject("b:p", {"verifies(block)"}, {}, {"format"}), subject("c:p", {"verifies(data) @multithread"})};
  const auto r = search(words(), s, t, Profile::legacy());
  REQUIRE(r.rows.size() == 1);  // b by its first area, c by its condition
  CHECK(id(s, r.rows[0]) == "a:p");
}

TEST_CASE("search: why a subject answers a task, and what stands in the way where it does not") {
  std::vector<Subject> s = {
      subject("a", {"decodes(frame) @valid_option", "reports(error_message, command_line)", "reports(message, long_help)", "keeps(table) @multithread", "decodes(table)"}),
      subject("b", {"decodes(frame)", "keeps(block)"}, {}, {"format"}),
      subject("c", {}),
      subject("d", {"verifies(checksum)"}),
      subject("e", {"keeps(table)"}),
      subject("cli", {"parses(cli_option, command_line)"}),
  };
  s[0].state = "stale";
  const auto t = task("repair: decodes(frame); reports(error_message, man_page); keeps(table); verifies(frame) | when: invalid_option | preserve: format");
  CHECK(why_text(words(), s, t, 0) ==
        "a: place 2 of 2, partial 0.50 (behind its code)\n"
        "  decodes(frame): not G1 decodes(frame) @valid_option, it holds only when valid_option, the task says invalid_option\n"
        "  reports(error_message,man_page): not G2 reports(error_message,command_line), command_line is not man_page\n"
        "  keeps(table): G4 keeps(table) @multithread, exact, only when multithread, 0.50\n"
        "  verifies(frame): it says nothing with verifies\n");
  CHECK(contains(why_text(words(), s, t, 1), "b: left out (preserve.defines: format)\n  decodes(frame): G1 decodes(frame), exact, 1.00\n"));
  CHECK(contains(why_text(words(), s, t, 1), "  keeps(table): not G2 keeps(block), block is not table\n"));
  CHECK(why_text(words(), s, t, 2) == "c: it has no formula yet\n");
  CHECK(contains(why_text(words(), s, t, 3), "d: not found\n"));
  CHECK(contains(why_text(words(), s, t, 3), "  verifies(frame): not G1 verifies(checksum), checksum is not frame\n"));
  // What a rule of the project expects beside the task.
  const auto cli = why_text(words(), s, task("parses(cli_option, command_line)"), 5);
  CHECK(contains(cli, "cli: place 1 of 1, exact 1.00\n  parses(cli_option,command_line): G1 parses(cli_option,command_line), exact, 1.00\n"));
  CHECK(contains(cli, "  +C1 displays(cli_option,long_help): it says nothing with displays\n"));
}

TEST_CASE("search: a task is read from JSON and from a line, its words are checked") {
  auto j = nlohmann::json::parse(R"js({"schema": "karkas.spec.task/1.1", "task": "H04", "kind": "repair", "need": [{"claim": "sets(cli_option, table)", "when": ["multithread"]}],
    "given": ["parses(cli_option, command_line)"], "context": ["multithread"], "preserve": {"defines": ["format"]}, "symptom": [{"claim": "reports(error_message, user)", "observed": "missing"}],
    "confidence": "medium", "proposed_concepts": [], "notes": "n"})js");
  auto t = task_from_json(j);
  REQUIRE(t);
  CHECK(t->need[0].str() == "sets(cli_option, table) @multithread");
  CHECK(t->symptom[0].observed == "missing");
  auto again = task_from_json(task_to_json(*t));
  REQUIRE(again);
  CHECK(task_to_json(*again) == task_to_json(*t));
  CHECK(check_task(words(), *t).empty());
  t->context.push_back("block");
  t->need.push_back(claim("verifies(blok)"));
  t->preserve.push_back("colour");
  const auto bad = check_task(words(), *t);
  CHECK(bad.size() == 3);
  CHECK(base::contains(bad[0], "blok"));
  CHECK_FALSE(task_from_json(nlohmann::json::parse(R"({"kind": "guess"})")));
  CHECK_FALSE(task_from_json(nlohmann::json::parse(R"js({"need": ["verifies(block"]})js")));
  CHECK_FALSE(parse_task("  "));
  CHECK(task("repair: verifies(block) @multithread; builds(table)").need.size() == 2);
}

TEST_CASE("search: a model may write what is seen as any kind of value") {
  const auto t = task_from_json(nlohmann::json::parse(R"js({"need": ["verifies(block)"], "symptom": [{"claim": "reports(message)", "observed": null}, {"claim": "reports(error_message)", "observed": 3}]})js"));
  REQUIRE(t);
  REQUIRE(t->symptom.size() == 2);
  CHECK(t->symptom[0].observed.empty());
  CHECK(t->symptom[1].observed == "3");
}

TEST_CASE("search: a task is one line and back") {
  const std::string line = "repair: verifies(block) @multithread; builds(table) | given: decodes(frame) | when: legacy & multithread | preserve: frame_format | symptom: reports(message)";
  const auto t = task(line);
  CHECK(t.need.size() == 2);
  REQUIRE(t.given.size() == 1);
  CHECK(t.given[0].str() == "decodes(frame)");
  CHECK(base::join(t.context, " ") == "legacy multithread");
  CHECK(base::join(t.preserve, " ") == "frame_format");
  REQUIRE(t.symptom.size() == 1);
  CHECK(task_line(t) == line);
  CHECK(task_line(task("builds(table)")) == "add: builds(table)");
  CHECK_FALSE(parse_task("repair: builds(table) | because: decodes(frame)"));
  CHECK_FALSE(parse_task("repair: builds(table) | given: decodes(frame"));
}

TEST_CASE("search: two hundred parts and ten needs at once, the same bytes every time") {
  std::vector<Subject> s;
  const std::vector<std::string> things = {"data", "block", "frame", "frame_header", "table", "checksum", "message", "cli_option"};
  const std::vector<std::string> preds = {"verifies", "builds", "decodes", "encodes", "stores", "writes"};
  for (std::size_t i = 0; i < 200; ++i) {
    std::vector<std::string> gives;
    for (std::size_t k = 0; k < 14; ++k) gives.push_back(preds[(i + k) % preds.size()] + "(" + things[(i * 3 + k * 5) % things.size()] + ")" + (k % 4 == 0 ? " @multithread" : ""));
    s.push_back(subject("b" + std::to_string(i) + ":p", gives, {"verifies(block)"}));
  }
  const auto t = task("verifies(block); builds(table); decodes(frame); encodes(block); stores(cli_option); writes(message); verifies(checksum); builds(frame); decodes(block); writes(table)");
  const auto start = std::chrono::steady_clock::now();
  const auto first = to_json(search(words(), s, t), s).dump();
  const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  CHECK_MESSAGE(ms < 2000, "it took ", ms, " ms");  // about 100 in a build without optimisation
  for (int i = 0; i < 5; ++i) CHECK(to_json(search(words(), s, t), s).dump() == first);
}
