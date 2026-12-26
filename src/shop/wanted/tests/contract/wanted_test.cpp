// A described block beside the ready ones (docs/adr/0103).
#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/wanted.hpp"

using namespace kk;
using shop::Match;

namespace {

const shop::Catalogue& all() {
  static const auto c = shop::open_shop({}, {});
  return c;
}

std::vector<std::string> names(const std::vector<shop::Hit>& hits) {
  std::vector<std::string> out;
  for (const auto& h : hits) out.push_back(h.node->id);
  return out;
}
std::vector<std::string> found(const shop::Wanted& w) { return names(shop::match(all(), w)); }
std::string first(const shop::Wanted& w) {
  const auto of = found(w);
  return of.empty() ? std::string() : of.front();
}
bool has(const std::vector<std::string>& v, std::string_view x) { return std::ranges::find(v, x) != v.end(); }

const shop::Hit& hit(const std::vector<shop::Hit>& hits, std::string_view id) {
  const auto it = std::ranges::find_if(hits, [&](const auto& h) { return h.node->id == id; });
  REQUIRE_MESSAGE(it != hits.end(), "no hit " << id << " among: " << base::join(names(hits), ", "));
  return *it;
}

// "Yes put(key, value) -> void; No": what a node has for the functions, or the guarantees by their number.
std::string functions(const shop::Hit& h) {
  std::vector<std::string> out;
  for (const auto& r : h.functions) {
    out.push_back(r.match == Match::No ? "No" : (r.match == Match::Yes ? "Yes " : "Near ") + all().find(r.node)->block->ports[r.at].signature());
  }
  return base::join(out, "; ");
}
std::string gives(const shop::Hit& h) {
  std::vector<std::string> out;
  for (const auto& r : h.gives) {
    out.push_back(r.match == Match::No ? "No" : (r.match == Match::Yes ? "Yes " : "Near ") + all().find(r.node)->block->gives[r.at].ref());
  }
  return base::join(out, "; ");
}

}  // namespace

TEST_CASE("wanted: nothing described is the whole library, a filter leaves what it names") {
  CHECK_FALSE(shop::Wanted{}.described());
  CHECK(found({}).size() == all().nodes.size());
  const auto data = found({.filter = {.group = "data"}});
  CHECK(has(data, "cache"));
  CHECK_FALSE(has(data, "login"));
  CHECK(found({.filter = {.language = "rust"}}).empty());

  // On SQLite: a block that has such code, a kit that brings one.
  const auto on = found({.filter = {.base = "sqlite"}});
  CHECK(has(on, "cache"));
  CHECK(has(on, "worker"));  // its job queue
  CHECK_FALSE(has(on, "undo"));
  CHECK_FALSE(has(on, "game"));
  // In a language it has no such code in there is none.
  CHECK(found({.filter = {.language = "cpp", .base = "sqlite"}}).empty());
  CHECK(found({.filter = {.group = "web", .language = "python", .base = "argon2"}}) == std::vector<std::string>{"login", "passwords"});  // the login takes them along
  // The passwords have no code in C++: those who take them along are there all the same.
  const auto cpp = found({.filter = {.language = "cpp"}});
  CHECK_FALSE(has(cpp, "passwords"));
  CHECK(has(cpp, "login"));
  CHECK(has(cpp, "web_service"));
}

TEST_CASE("wanted: a few words find a block, in English and in Russian, a filter goes on holding") {
  CHECK(first({.words = "keeps values for a minute, not more than a thousand"}) == "cache");
  CHECK(first({.words = "кеш со сроком жизни"}) == "cache");
  CHECK(first({.words = "повторить неудачный вызов"}) == "retry");
  CHECK(found({.words = "zebra"}).empty());
  CHECK_FALSE(has(found({.words = "cache", .filter = {.group = "web"}}), "cache"));
}

TEST_CASE("wanted: a few words that ask for what only the code on a base gives name that base") {
  const auto base = [](const std::string& words, std::string_view id, const shop::Filter& only = {}) { return hit(shop::match(all(), {.words = words, .filter = only}), id).base; };
  // Kept over a restart, known to several processes, in a database: however people say it.
  for (const std::string words : {"a cache that survives a restart", "кэш, который переживает перезапуск", "хранить посчитанное минуту, не теряется при перезапуске", "persistent cache", "кэш на диске",
                                  "cache on SQLite", "a cache several processes share", "кэш, общий для процессов", "cache in a database", "кэш в базе данных"}) {
    CAPTURE(words);
    CHECK(base(words, "cache") == "sqlite");
  }
  CHECK(base("rate limiter that holds after a restart", "rate_limiter") == "sqlite");
  CHECK(base("повтор платежа и после перезапуска не проходит дважды", "idempotency") == "sqlite");
  CHECK(base("поиск, индекс на диске", "search_index") == "sqlite");
  CHECK(base("хранить пароли, Argon2id", "passwords") == "argon2");
  CHECK(base("пароли на argon2", "passwords") == "argon2");
  CHECK(base("пароли, как советует OWASP", "passwords") == "argon2");
  // What the block does in any case needs none, nor does a word that is only like one of these.
  for (const std::string words : {"keeps values for a minute, not more than a thousand", "a cache for the contents of files", "кеш со сроком жизни", "кэш, запись можно перезаписать", "a cache that restores what was there",
                                  "a cache for each person"}) {
    CAPTURE(words);
    CHECK(base(words, "cache").empty());
  }
  CHECK(base("jobs for several workers, the urgent first", "job_queue").empty());
  CHECK(base("a queue to process pictures", "job_queue").empty());
  CHECK(base("очередь заданий, которую разбирают несколько работников", "job_queue").empty());
  // Only where there is such code, and on no other base than the one that is asked for.
  CHECK(base("a cache that survives a restart", "cache", {.language = "cpp"}).empty());
  CHECK(base("a cache that survives a restart", "cache", {.language = "python", .base = "sqlite"}) == "sqlite");
  // What comes along may have it.
  const auto hits = shop::match(all(), {.words = "вход по паролю, перезапуск никого не разлогинит"});
  for (const char* id : {"login", "sessions"}) {
    CHECK(hit(hits, id).base == "sqlite");
    CHECK(hit(hits, id).base_node == "sessions");
  }
}

TEST_CASE("wanted: functions are matched by their names, by other words for the same, by how many arguments they take") {
  auto hits = shop::match(all(), {.functions = {"get(key)", "put(key, value) -> void", "count()"}});
  REQUIRE_FALSE(hits.empty());
  CHECK(hits.front().node->id == "cache");
  CHECK(hits.front().met() == 3);
  CHECK(functions(hits.front()) == "Yes get(key) -> value; Yes put(key, value) -> void; Near size() -> int");
  CHECK(hits.front().score > 0.8);

  // Another number of arguments, another word for it, a word of the thing it is done with.
  hits = shop::match(all(), {.functions = {"put(key)", "delete(key)", "getValue", "fly_away"}});
  CHECK(functions(hit(hits, "cache")) == "Near put(key, value) -> void; Near remove(key) -> bool; Near get(key) -> value; No");
  // signIn, sign_in and "sign in" are one name; Russian verbs mean the same functions.
  CHECK(functions(hit(shop::match(all(), {.functions = {"signIn(name, password)"}}), "login")) == "Yes sign_in(name, password) -> answer");
  CHECK(functions(hit(shop::match(all(), {.functions = {"добавить(задание, срочность)", "взять"}}), "job_queue")) ==
        "Near add(job, urgency) -> int; Near take() -> job");
  CHECK(found({.functions = {"fly_away"}}).empty());
}

TEST_CASE("wanted: guarantees are matched by their words, by what they claim, or as those of a block") {
  auto hits = shop::match(all(), {.gives = {"запись исчезает, когда вышел её срок"}});
  REQUIRE_FALSE(hits.empty());
  CHECK(hits.front().node->id == "cache");
  CHECK(gives(hits.front()) == "Yes cache.G3");

  hits = shop::match(all(), {.gives = {"never more entries than the limit", "the moon is made of cheese"}});
  CHECK(gives(hit(hits, "cache")) == "Yes cache.G4; No");

  // Half of what a line says is something like it, less is not.
  hits = shop::match(all(), {.gives = {"there are never more values than a million", "entries never exceed a million bytes", "an entry is gone when its time is over"}});
  CHECK(gives(hit(hits, "cache")) == "Near cache.G4; No; Yes cache.G3");

  // One of a block means what it claims: whoever claims the same or more has it, who does it with other things is near.
  hits = shop::match(all(), {.gives = {"sessions.G2"}});
  CHECK(hits.front().node->id == "sessions");
  CHECK(gives(hits.front()) == "Yes sessions.G2");
  CHECK(gives(hit(shop::match(all(), {.gives = {"drops(session) @expired"}}), "sessions")) == "Yes sessions.G2");
  // A claim with a word nobody knows is a text like any other.
  CHECK(found({.gives = {"flies(pig)"}}).empty());
}

TEST_CASE("wanted: what the code gives on a base answers a line too, with the base it takes") {
  for (const char* line : {"survives a restart", "переживает перезапуск"}) {
    CAPTURE(line);
    const auto& row = hit(shop::match(all(), {.gives = {line}}), "job_queue").gives.front();
    CHECK(row.match == Match::Yes);
    CHECK(row.node == "job_queue");
    CHECK(row.base == "sqlite");
  }
  // Said in other words it is something like it.
  for (const char* line : {"is kept on the disk", "хранится в базе данных", "persistent"}) {
    CAPTURE(line);
    const auto& row = hit(shop::match(all(), {.gives = {line}}), "job_queue").gives.front();
    CHECK(row.match == Match::Near);
    CHECK(row.base == "sqlite");
  }
  // Only where there is such code, and only on the base that is asked for.
  CHECK_FALSE(has(found({.gives = {"survives a restart"}, .filter = {.language = "cpp"}}), "job_queue"));
  CHECK(has(found({.gives = {"other programs read the stored text"}, .filter = {.language = "python"}}), "passwords"));
  CHECK(shop::match(all(), {.gives = {"other programs read the stored text"}, .filter = {.base = "sqlite"}}).empty());
  // What the block guarantees in any case needs no base.
  CHECK(hit(shop::match(all(), {.gives = {"an entry is gone as soon as its time is over"}}), "cache").gives.front().base.empty());
  // It is no claim: a choice of several is made for the other lines.
  CHECK(shop::together(all(), {.gives = {"survives a restart, several processes share it"}, .filter = {.group = "data"}}).options.empty());
  const auto two = shop::together(all(), {.gives = {"survives a restart, several processes share it", "sessions.G3"}});
  REQUIRE_FALSE(two.options.empty());
  CHECK(two.options.front().nodes == std::vector<std::string>{"sessions"});
}

TEST_CASE("wanted: one block goes before a kit whose blocks have more of it between them") {
  const auto hits = shop::match(all(), {.functions = {"take()", "add(job)"}, .gives = {"nothing is lost by a restart"}});
  REQUIRE_FALSE(hits.empty());
  CHECK(hits.front().node->id == "job_queue");
  CHECK(has(names(hits), "worker"));  // a kit is shown all the same
}

TEST_CASE("wanted: what a block takes along answers for it, whoever does it himself goes before it") {
  auto hits = shop::match(all(), {.functions = {"sign_in(name, password)"}, .gives = {"the password is never stored as it is"}});
  REQUIRE_FALSE(hits.empty());
  CHECK(hits.front().node->id == "login");
  CHECK(hits.front().met() == 2);
  CHECK(hits.front().functions.front().node == "login");
  CHECK(hits.front().gives.front().node == "passwords");
  hits = shop::match(all(), {.gives = {"the password is never stored as it is"}});
  REQUIRE(hits.size() > 1);
  CHECK(hits[0].node->id == "passwords");
  CHECK(hits[1].node->id == "login");
  CHECK(hits[1].score < hits[0].score);
}

TEST_CASE("wanted: words, functions and guarantees count together, a kit has what it brings") {
  const auto hits = shop::match(all(), {.words = "очередь заданий", .functions = {"take", "done"}, .gives = {"упавшее задание возвращается"}});
  REQUIRE_FALSE(hits.empty());
  CHECK(hits.front().node->id == "job_queue");
  const auto& kit = hit(hits, "worker");
  CHECK(kit.functions.front().node == "job_queue");
  CHECK(kit.score < hits.front().score);
  CHECK(std::ranges::is_sorted(hits, std::ranges::greater{}, &shop::Hit::score));
  for (const auto& h : hits) {
    CHECK(h.functions.size() == 2);
    CHECK(h.gives.size() == 1);
  }
}

TEST_CASE("wanted: what no block gives alone is given by the smallest choice of several") {
  const auto c = shop::together(all(), {.gives = {"sessions.G2", "rate_limiter.G1", "сохранённый текст никогда не повторяется и не выдаёт пароль"}});
  REQUIRE_FALSE(c.options.empty());
  CHECK(c.open.empty());
  for (const char* id : {"sessions", "rate_limiter", "passwords"}) {
    CAPTURE(id);
    CHECK(std::ranges::any_of(c.options, [&](const auto& o) { return has(o.blocks, id); }));
  }
  CHECK(shop::together(all(), {.words = "cache"}).options.empty());
}

TEST_CASE("wanted: several are put together of what the filter lets through, what they take comes along") {
  const auto web = shop::together(all(), {.gives = {"cache.G3", "login.G1"}, .filter = {.group = "web"}});
  REQUIRE_FALSE(web.options.empty());
  for (const auto& o : web.options) {
    CHECK_FALSE(has(o.blocks, "cache"));
    CHECK(has(o.blocks, "rate_limiter"));  // reliability, but the login works with it
  }
  REQUIRE(web.open.size() == 1);
  CHECK(web.open.front().str() == all().find("cache")->block->gives[2].claim.str());
  // A line in plain words means what the blocks of that topic say, though another one says it too.
  const auto gone = shop::together(all(), {.gives = {"a closed session is gone, its time is over"}, .filter = {.group = "web"}});
  REQUIRE_FALSE(gone.options.empty());
  CHECK(gone.options.front().nodes == std::vector<std::string>{"sessions"});
}

TEST_CASE("wanted: the languages of a choice are those all of it has code in") {
  CHECK(shop::languages_of(all(), {"cache"}) == std::vector<std::string>{"cpp", "javascript", "python"});
  CHECK(shop::languages_of(all(), {"cache", "nothing"}).empty());
  const auto kit = shop::languages_of(all(), {"web_service"});
  CHECK(has(kit, "python"));
}

TEST_CASE("wanted: the description as text") {
  CHECK(shop::to_text(shop::Wanted{}).empty());
  const auto text = shop::to_text(shop::Wanted{.words = " keeps pages ", .functions = {"get(key)", ""}, .gives = {"never more than the limit"}, .filter = {.language = "python", .base = "sqlite"}});
  CHECK(text == "keeps pages\nfunctions: get(key)\nguarantees:\n- never more than the limit\nlanguage: Python\nstands on: sqlite\n");
}
