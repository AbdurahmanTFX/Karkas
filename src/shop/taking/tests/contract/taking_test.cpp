#include "kk/shop/taking.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/drift.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/gen.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/validate.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using kk::test::read;
using kk::test::write;

namespace {

const shop::Catalogue& catalogue() {
  static const auto c = shop::open_shop({}, {});
  return c;
}

// "shop:cache@3", as the card of a taken block names its node.
std::string named(const std::string& id) { return "shop:" + id + "@" + std::to_string(catalogue().find(id)->version); }

struct Project {
  explicit Project(const std::string& lang, const std::string& entry = "thread  main\n") {
    write(dir / "project.ksl", "@project notes_app\nlang    " + lang + "\n");
    if (!entry.empty()) write(dir / "blocks/app/block.ksl", "@block app\npurpose starts the program\nkind    entry\n" + entry);
  }
  void block(const std::string& id, const std::string& lines) const {
    write(dir / ("blocks/" + base::replace_all(id, ".", "/") + "/block.ksl"), "@block " + id + "\npurpose does what " + id + " does\n" + lines);
  }
  [[nodiscard]] project::Schema schema() const {
    auto s = project::load_schema(dir.path());
    REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
    return std::move(*s);
  }
  shop::TakePlan plan(const std::vector<std::string>& nodes, const shop::TakeOptions& o = {}) const {
    auto p = shop::plan_take(schema(), catalogue(), nodes, o);
    REQUIRE_MESSAGE(p, (p ? "" : p.error().str()));
    return std::move(*p);
  }
  std::string refusal(const std::vector<std::string>& nodes, const shop::TakeOptions& o = {}) const {
    const auto p = shop::plan_take(schema(), catalogue(), nodes, o);
    REQUIRE_FALSE(p);
    return p.error().message;
  }
  void apply(const std::string& diff) const {
    const auto lines = edit::parse_diff(diff);
    REQUIRE_MESSAGE(lines, (lines ? "" : lines.error().str()));
    const auto r = edit::apply_diff(dir.path(), *lines);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    for (const auto& i : r->issues) FAIL_CHECK(i.str());
  }
  shop::Laid take(const std::vector<std::string>& nodes, const shop::TakeOptions& o = {}) const {
    apply(plan(nodes, o).diff);
    return lay();
  }
  shop::Laid lay() const {
    auto l = shop::lay_code(dir.path(), catalogue());
    REQUIRE_MESSAGE(l, (l ? "" : l.error().str()));
    return std::move(*l);
  }
  // `karkas check` has nothing to say of the cards.
  void clean_cards() const {
    for (const auto& i : project::check_schema(schema())) FAIL_CHECK(i.str());
  }
  // Nor of the code; `but` begins what it may say.
  void clean(const std::string& but = "nothing") const {
    clean_cards();
    for (const auto& i : analysis::check_drift(schema())) {
      if (!i.str().starts_with(but)) FAIL_CHECK(i.str());
    }
  }
  test::TempDir dir{"taking"};
};

std::string all(const std::vector<std::string>& lines) { return base::join(lines, "\n"); }
bool has(const std::string& text, const std::string& what) { return base::contains(text, what); }

}  // namespace

TEST_CASE("take: the card of a node as a change of the schema") {
  const Project p("python");
  const auto plan = p.plan({"cache"});
  CHECK(plan.blocks == std::vector<std::string>{"cache"});
  CHECK(all(plan.notes).empty());
  CHECK(plan.diff ==
        "+ @block cache\n"
        "+ purpose keeps what was computed for a while: a limit of entries, a time to live\n"
        "+ kind    leaf\n"
        "+ thread  main\n"
        "+ est     S\n"
        "+ origin  shop:cache@3\n"
        "+ fn      get(key) -> value\n"
        "+ fn      put(key, value) -> void\n"
        "+ fn      remove(key) -> bool\n"
        "+ fn      size() -> int\n"
        "+ inv     a value that was put comes back until it is replaced or removed\n"
        "+ inv     when there is no room the entry nobody asked for the longest goes, one whose time is over before it\n"
        "+ inv     an entry is gone as soon as its time is over, not a moment later\n"
        "+ inv     there are never more entries than the limit\n"
        "+ note    value: what put was given for the key; nothing when there is none or its time is over (None, undefined, an empty optional)\n"
        "+ note    made with Cache(limit, ttl?, clock?)\n");
  p.apply(plan.diff);
  p.clean_cards();
}

TEST_CASE("take: what a node works with comes too, what is there is used") {
  const Project p("python");
  const auto plan = p.plan({"login"});
  CHECK(plan.blocks == std::vector<std::string>{"passwords", "sessions", "rate_limiter", "login"});
  p.apply(p.plan({"sessions"}).diff);
  const auto rest = p.plan({"login"});
  CHECK(rest.blocks == std::vector<std::string>{"passwords", "rate_limiter", "login"});
  CHECK(all(rest.notes) == "sessions is there already");
  CHECK(p.refusal({"sessions"}) == "the project has it already: sessions");
  // A kit is no block of its own.
  CHECK(p.plan({"desktop_editor"}).blocks == std::vector<std::string>{"undo", "save_file", "settings", "messages", "search_index", "event_bus"});
  // Named twice, or named and taken along: once.
  CHECK(p.plan({"cache", "login", "passwords", "cache"}).blocks == std::vector<std::string>{"cache", "passwords", "rate_limiter", "login"});
}

TEST_CASE("take: a block says which others it works with, by the names they have here (ADR 0123)") {
  const Project p("python");
  const auto origin = [&](const project::Schema& s, const std::string& id) { return s.find(id)->from_shop()->takes; };
  p.take({"login"});
  using Ids = std::vector<std::string>;
  CHECK((origin(p.schema(), "login") == Ids{"passwords", "sessions", "rate_limiter"}));
  CHECK(origin(p.schema(), "sessions").empty());
  CHECK(p.schema().find("login")->calls.empty());  // it is handed them, its code names nobody

  const Project q("python");
  q.take({"sessions"});
  q.block("web", "kind    group\n");
  q.take({"login"}, {.into = "web"});
  CHECK((origin(q.schema(), "web.login") == Ids{"web.passwords", "sessions", "web.rate_limiter"}));

  const Project a("python");  // the card of an architect that only names it
  a.block("login", "kind    leaf\norigin  shop:login\n");
  a.block("sessions", "kind    leaf\norigin  shop:sessions\n");
  REQUIRE(shop::fill_cards(a.dir.path(), catalogue()));
  CHECK((origin(a.schema(), "login") == Ids{"sessions"}));
}

TEST_CASE("take: into a group, with the links of the blocks that use it") {
  const Project p("python", "thread  ui\n");
  p.block("data", "kind    group\n");
  p.block("data.store", "kind    leaf\nthread  main\nfn      load() -> text\ninv     loads\n");
  const auto plan = p.plan({"cache"}, {.into = "data", .language = "", .users = {"app"}, .anyway = false});
  CHECK(plan.blocks == std::vector<std::string>{"data.cache"});
  CHECK(has(plan.diff, "+ @block data.cache\n"));
  CHECK(has(plan.diff, "+ thread  ui\n"));  // of the only one that calls it: it has no locks
  CHECK(has(plan.diff, "~ @block app\n+ call    data.cache:get\n"));
  p.apply(plan.diff);
  p.clean_cards();
  // On two threads the program has to say how they meet.
  const auto two = p.plan({"undo"}, {.into = "", .language = "", .users = {"app", "data.store"}, .anyway = false});
  CHECK(has(two.diff, "+ thread  main\n"));
  CHECK(has(all(two.notes), "threads"));
}

TEST_CASE("take: a project without anything gets its entry block") {
  const Project p("python", "");
  const auto plan = p.plan({"cache", "undo"});
  CHECK(plan.blocks == std::vector<std::string>{"cache", "undo", "app"});
  CHECK(has(plan.diff, "+ @block app\n+ purpose starts the program\n+ kind    entry\n+ thread  main\n+ call    cache:get\n+ call    undo:"));
  p.apply(plan.diff);
  p.clean_cards();
}

TEST_CASE("take: what cannot be done is said") {
  const Project p("python");
  p.block("data", "kind    group\n");
  p.block("data.cache", "kind    leaf\nthread  main\nfn      get() -> int\ninv     gets\n");
  CHECK(has(p.refusal({"cach"}), "there is no node 'cach' (cache?)"));
  CHECK(has(p.refusal({}), "no node"));
  CHECK(p.refusal({"cache"}, {.into = "data", .language = "", .users = {}, .anyway = false}) == "data.cache is a block of the project already: take the node into another group");
  CHECK(p.refusal({"cache"}, {.into = "ui", .language = "", .users = {}, .anyway = false}) == "there is no group 'ui'");
  CHECK(p.refusal({"cache"}, {.into = "data.cache", .language = "", .users = {}, .anyway = false}) == "there is no group 'data.cache'");
  CHECK(p.refusal({"cache"}, {.into = "", .language = "", .users = {"shell"}, .anyway = false}) == "there is no block 'shell' that could call it");
  CHECK(p.refusal({"cache"}, {.into = "", .language = "", .users = {"data"}, .anyway = false}) == "there is no block 'data' that could call it");
  CHECK(p.refusal({"cache"}, {.into = "", .language = "javascript", .users = {}, .anyway = false}) == "the project has no javascript (lang python)");
  // Two modules of one name cannot be told apart.
  write(p.dir / "blocks/data/cache/cache.py", "def get():\n    return 1\n");
  CHECK(has(p.refusal({"cache"}), "blocks/data/cache/cache.py"));
  const Project notes("notes", "");
  CHECK(has(notes.refusal({"cache"}), "notes"));
}

TEST_CASE("take: into imported code only when a person says so") {
  const Project p("python");
  write(p.dir / "src/old.py", "def old():\n    return 1\n");
  p.block("old", "kind    leaf\nthread  main\nfiles   src/old.py\n");
  CHECK(has(p.refusal({"cache"}), "--anyway"));
  CHECK(p.plan({"cache"}, {.into = "", .language = "", .users = {}, .anyway = true}).blocks.size() == 1);
}

TEST_CASE("take: the language of the code") {
  // Several languages: the card says which one was taken.
  const Project both("python javascript");
  CHECK(has(both.plan({"cache"}).diff, "+ origin  shop:cache@3 lang=python\n"));
  CHECK(has(both.plan({"cache"}, {.into = "", .language = "javascript", .users = {}, .anyway = false}).diff, "+ origin  shop:cache@3 lang=javascript\n"));
  // Not settled: somebody has to say it.
  const Project open("auto");
  CHECK(has(open.refusal({"cache"}), "lang auto"));
  CHECK(has(open.plan({"cache"}, {.into = "", .language = "python", .users = {}, .anyway = false}).diff, "+ origin  shop:cache@3 lang=python\n"));
  // Without code in it: the card and the cases it is checked by; the agents write the rest.
  const Project go("go");
  const auto plan = go.plan({"cache"});
  CHECK(has(plan.diff, "+ inv     there are never more entries than the limit (cases: never more than the limit; a limit of nothing keeps nothing)\n"));
  CHECK(has(all(plan.notes), "cache has no code in go"));
  go.apply(plan.diff);
  go.clean_cards();
  const auto laid = go.lay();
  CHECK(laid.blocks.empty());
  CHECK(laid.files.empty());
}

// The languages of what a diff takes from the shop.
std::set<std::string> languages_in(const std::string& diff) {
  std::set<std::string> out;
  for (const auto& line : base::split(diff, '\n')) {
    if (!has(line, "origin  shop:")) continue;
    const auto at = line.find("lang=");
    out.insert(at == std::string::npos ? "" : line.substr(at + 5, line.find(' ', at) - at - 5));
  }
  return out;
}
using Languages = std::set<std::string>;

TEST_CASE("take: what works together comes in one language") {
  // passwords has no code in C++: a login in C++ could not call it.
  const Project two("cpp python");
  CHECK(languages_in(two.plan({"cache"}).diff) == Languages{"cpp"});
  CHECK(languages_in(two.plan({"login"}).diff) == Languages{"python"});
  CHECK(languages_in(two.plan({"cache", "passwords"}).diff) == Languages{"python"});
  const auto said = two.plan({"login"}, {.language = "cpp"});  // somebody said so: the passwords are a card without code, for C++ too
  CHECK(languages_in(said.diff) == Languages{"cpp"});
  CHECK(has(all(said.notes), "passwords has no code in cpp: its card says what it guarantees and by which cases, the agents write it"));
  // A wanted base goes before the order of the project, one language before the base.
  const Project all_three("cpp javascript python");
  CHECK(languages_in(all_three.plan({"cache", "undo"}, {.bases = {"sqlite"}}).diff) == Languages{"javascript"});
  CHECK(languages_in(two.plan({"login"}, {.bases = {"sqlite"}}).diff) == Languages{"python"});
  // What the project has already decides too.
  const Project has_it("cpp javascript python");
  CHECK(languages_in(has_it.plan({"login"}).diff) == Languages{"javascript"});
  (void)has_it.take({"passwords"}, {.language = "python"});
  CHECK(languages_in(has_it.plan({"login"}).diff) == Languages{"python"});
}

TEST_CASE("fill: cards that work together get one language, the others the first of the project") {
  const Project p("cpp python");
  const auto card = [](const std::string& node) { return "+ @block " + node + "\n+ origin shop:" + node + "\n"; };
  const auto full = [&](const std::string& diff) {
    const auto r = shop::fill_change(p.schema(), catalogue(), diff);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return *r;
  };
  CHECK(languages_in(full(card("login") + card("passwords") + card("sessions"))) == Languages{"python"});
  CHECK(languages_in(full(card("sessions") + card("login"))) == Languages{"cpp"});  // the passwords are somebody else's
  // One of them names its language, or what only one language has.
  const Project q("cpp javascript python");
  const auto filled = [&](const std::string& diff) {
    const auto r = shop::fill_change(q.schema(), catalogue(), diff);
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return languages_in(*r);
  };
  CHECK(filled(card("login") + "+ @block passwords\n+ origin shop:passwords lang=python\n" + card("sessions")) == Languages{"python"});
  CHECK(filled(card("login") + "+ @block sessions\n+ origin shop:sessions base=sqlite\n") == Languages{"javascript"});
  const auto apart = full(card("cache") + card("passwords"));
  CHECK(has(apart, "shop:cache@3 lang=cpp"));
  CHECK(has(apart, "shop:passwords@2 lang=python"));
  // The same for cards a person wrote.
  for (const char* node : {"login", "passwords", "sessions"}) write(p.dir / "blocks" / node / "block.ksl", std::string("@block ") + node + "\norigin  shop:" + node + "\n");
  REQUIRE(shop::fill_cards(p.dir.path(), catalogue()));
  for (const char* node : {"login", "passwords", "sessions"}) CHECK(has(read(p.dir / "blocks" / node / "block.ksl"), named(node) + " lang=python"));
}

TEST_CASE("take: a variant of the code that stands on something else (ADR 0103)") {
  auto on = [](std::vector<std::string> bases, const std::string& language = "") {
    shop::TakeOptions o;
    o.bases = std::move(bases);
    o.language = language;
    return o;
  };
  const Project p("python");
  const auto plan = p.plan({"cache"}, on({"sqlite"}));
  CHECK(has(plan.diff, "+ origin  shop:cache@3 base=sqlite\n"));
  CHECK(has(plan.diff, "+ note    made with Cache(limit, ttl?, clock?, path?)\n"));
  CHECK(has(plan.diff, "+ note    on SQLite: " + catalogue().find("cache")->stands_on({"sqlite"})->text + "\n"));
  CHECK(all(plan.notes) == "");
  p.apply(plan.diff);
  p.clean_cards();
  // Several languages: the first one with such code, and what it needs is said.
  const Project both("cpp javascript python");
  const auto script = both.plan({"cache"}, on({"sqlite"}));
  CHECK(has(script.diff, "+ origin  shop:cache@3 lang=javascript base=sqlite\n"));
  CHECK(has(script.diff, ". Needs Node 22.13+\n"));
  CHECK(all(script.notes) == "cache needs Node 22.13+");
  CHECK(has(both.plan({"cache"}, on({"sqlite"}, "python")).diff, "+ origin  shop:cache@3 lang=python base=sqlite\n"));
  CHECK(has(both.plan({"cache"}).diff, "+ origin  shop:cache@3 lang=cpp\n"));
  // What comes along and has no such code comes with its own.
  const auto login = p.plan({"login"}, on({"sqlite"}));
  CHECK(has(login.diff, "+ origin  shop:sessions@3 base=sqlite\n"));
  CHECK(has(login.diff, "+ origin  shop:passwords@2\n"));
  CHECK(all(login.notes) == "passwords, login stand on no sqlite: with their own code");
  // Several bases: each takes the first it has such code for.
  const auto each = p.plan({"login"}, on({"sqlite", "argon2"}));
  CHECK(has(each.diff, "+ origin  shop:sessions@3 base=sqlite\n"));
  CHECK(has(each.diff, "+ origin  shop:passwords@2 base=argon2\n"));
  CHECK(all(each.notes) == "passwords needs argon2-cffi 25.1.0 (MIT)\nlogin stands on no sqlite or argon2: with its own code");
  CHECK(both.refusal({"cache"}, on({"sqlite", "argon2"})) == "cache: no code that stands on argon2, there is some on sqlite");
  CHECK(p.refusal({"undo"}, on({"sqlite"})) == "undo: no code that stands on sqlite");
  CHECK(p.refusal({"rate_limiter"}, on({"redis"})) == "rate_limiter: no code that stands on redis, there is some on sqlite");
  CHECK(has(both.refusal({"undo"}, on({"sqlite"}, "cpp")), "undo: no code that stands on sqlite"));
  const Project page("html css javascript");
  CHECK(has(page.refusal({"cache"}, on({"sqlite"})), "cache needs node:sqlite, a page has none"));
}

TEST_CASE("take: a C++ card says the types of the header") {
  const Project p("cpp");
  const auto plan = p.plan({"cache", "retry"});
  CHECK(has(plan.diff, "+ fn      get(key) -> optional<Value>\n"));
  CHECK(has(plan.diff, "+ fn      put(key, value) -> void\n"));
  CHECK(has(plan.diff, "+ fn      size() -> size_t\n"));
  CHECK(has(plan.diff, "+ fn      retry(call, options) -> Outcome\n"));
  CHECK_FALSE(has(plan.diff, "made with"));  // the header says it
}

TEST_CASE("take: a Python or JavaScript card says the parameters of the code") {
  const Project p("python javascript");
  CHECK(has(p.plan({"retry"}).diff, "+ fn      retry(call, attempts?, first?, longest?, final?, sleep?, chance?) -> result\n"));
  CHECK(has(p.plan({"logger"}).diff, "+ note    made with Logger(sink, level?, keep?, secrets?, now?)\n"));
  const shop::TakeOptions js{.into = "", .language = "javascript", .users = {}, .anyway = false};
  CHECK(has(p.plan({"retry"}, js).diff, "+ fn      retry(call, options?) -> result\n"));
  CHECK(has(p.plan({"logger"}, js).diff, "+ note    made with Logger(sink, {level?, keep?, secrets?, now?}?)\n"));
  CHECK(has(p.plan({"sessions"}, js).diff, "+ fn      close_all(user) -> int\n"));
}

TEST_CASE("take: as a change that waits, its reason tells what to know about the nodes") {
  const Project p("rust");
  shop::TakeOptions how;
  how.users = {"app"};
  const auto taken = shop::take(p.dir.path(), catalogue(), {"cache", "retry"}, how, "human");
  REQUIRE_MESSAGE(taken, (taken ? "" : taken.error().str()));
  CHECK(taken->change.id == "C-0001");
  CHECK(taken->change.status.value == "pending");
  CHECK(taken->change.from.value == "human");
  CHECK(taken->blocks == std::vector<std::string>{"cache", "retry"});
  REQUIRE(taken->notes.size() == 2);
  CHECK(base::contains(taken->notes[0], "cache has no code in rust"));
  // Whoever approves it reads the notes there.
  CHECK(taken->change.reason.value == "takes cache, retry from the library; " + taken->notes[0] + "; " + taken->notes[1]);
  CHECK(base::contains(read(p.dir / ".karkas/changes/C-0001.ksl"), "retry has no code in rust"));
  // Why not, and nothing is written.
  const auto none = shop::take(p.dir.path(), catalogue(), {"cach"}, how, "human");
  REQUIRE_FALSE(none);
  CHECK(base::contains(none.error().message, "there is no node 'cach'"));
  CHECK_FALSE(std::filesystem::exists(p.dir / ".karkas/changes/C-0002.ksl"));
}

TEST_CASE("fill: a card that only names a node gets the rest from the shop") {
  const Project p("python");
  auto card = [](const std::string& text) {
    auto b = project::parse_block_text("@block data.cache\n" + text, "blocks/data/cache/block.ksl");
    REQUIRE_MESSAGE(b, (b ? "" : b.error().str()));
    return std::move(*b);
  };
  const auto s = p.schema();
  const auto full = shop::fill_card(s, catalogue(), card("origin  shop:cache\nnote    prices of the last hour\n"));
  REQUIRE_MESSAGE(full, (full ? "" : full.error().str()));
  CHECK(full->id == "data.cache");
  CHECK(full->purpose.value == catalogue().find("cache")->purpose);
  CHECK(full->origin.value == "shop:cache@3");
  CHECK(full->ports.size() == 4);
  CHECK(full->invs.size() == 4);
  REQUIRE(full->notes.size() == 3);
  CHECK(full->notes[0].text.starts_with("value: "));
  CHECK(full->notes[1].text == "made with Cache(limit, ttl?, clock?)");
  CHECK(full->notes[2].text == "prices of the last hour");
  CHECK(full->gives.empty());  // with the code
  // What it is for in this project may be said, what it does may be repeated.
  const auto own = shop::fill_card(s, catalogue(), card("purpose keeps the prices of the last hour\nkind    leaf\nthread  net\norigin  shop:cache@3\nfn      get(name) -> price\n"));
  REQUIRE_MESSAGE(own, (own ? "" : own.error().str()));
  CHECK(own->purpose.value == "keeps the prices of the last hour");
  CHECK(own->thread.value == "net");
  CHECK(own->ports.size() == 4);
  CHECK(own->ports[0].signature() == "get(key) -> value");
  auto refused = [&](const std::string& text) {
    const auto r = shop::fill_card(s, catalogue(), card(text));
    REQUIRE_FALSE(r);
    return r.error().message;
  };
  CHECK(has(refused("origin  shop:cach\n"), "there is no node 'cach' (cache?)"));
  CHECK(has(refused("origin  shop:web_service\n"), "web_service is a kit"));
  CHECK(has(refused("origin  shop:cache@7\n"), "version 3"));
  CHECK(has(refused("origin  shop:cache\nfn      fetch(key) -> value\n"), "no function fetch: get, put, remove, size"));
  CHECK(has(refused("origin  shop:cache\ninv     it survives a restart\n"), "it survives a restart"));
  CHECK(has(refused("origin  shop:cache\ncall    app:run\n"), "links"));
  CHECK(has(refused("origin  shop:cache\nin      key Text\n"), "in key"));
  // The code it stands on may be named (ADR 0103).
  const auto kept = shop::fill_card(s, catalogue(), card("origin  shop:cache base=sqlite\n"));
  REQUIRE_MESSAGE(kept, (kept ? "" : kept.error().str()));
  CHECK(kept->origin.value == "shop:cache@3 base=sqlite");
  CHECK(has(refused("origin  shop:cache base=redis\n"), "cache has no code that stands on redis: there is some on sqlite"));
  CHECK(has(refused("origin  shop:undo base=sqlite\n"), "undo has no code that stands on sqlite: leave base= out"));
  // A card without an origin is not the shop's.
  CHECK(shop::fill_card(s, catalogue(), card("purpose keeps\nkind    leaf\n"))->ports.empty());
}

TEST_CASE("fill: the short card of a block that is there keeps what the project has") {
  const Project p("python");
  auto card = [](const std::string& text) { return *project::parse_block_text("@block cache\nkind    leaf\n" + text, "blocks/cache/block.ksl"); };
  p.apply(p.plan({"cache"}).diff);
  const auto again = shop::fill_card(p.schema(), catalogue(), card("purpose keeps prices\norigin  shop:cache\n"));
  REQUIRE_MESSAGE(again, (again ? "" : again.error().str()));
  CHECK(again->purpose.value == "keeps prices");
  CHECK(again->ports.size() == 4);
  // By now it is a block of the project: a function of its own stays, a whole card goes as it is.
  p.apply("~ @block cache\n+ fn clear() -> void\n");
  CHECK(shop::fill_card(p.schema(), catalogue(), card("purpose keeps prices\norigin  shop:cache\n"))->ports.size() == 5);
  CHECK(shop::fill_card(p.schema(), catalogue(), card("purpose keeps prices\norigin  shop:cache\nfn      clear() -> void\n"))->ports.size() == 1);
}

TEST_CASE("fill: the cards a person wrote") {
  const Project p("python", "thread  main\ncall    data.prices:get\ncall    limits:take\n");
  p.block("data", "kind    group\n");
  write(p.dir / "blocks/data/prices/block.ksl", "@block data.prices\npurpose keeps the prices of the last hour\nkind    leaf\norigin  shop:cache\n");
  write(p.dir / "blocks/limits/block.ksl", "@block limits\nkind    leaf\norigin  shop:rate_limiter\n");
  const auto filled = shop::fill_cards(p.dir.path(), catalogue());
  REQUIRE_MESSAGE(filled, (filled ? "" : filled.error().str()));
  CHECK(all(*filled) == "data.prices\nlimits");
  p.clean_cards();
  CHECK(p.schema().find("data.prices")->purpose.value == "keeps the prices of the last hour");
  CHECK(shop::fill_cards(p.dir.path(), catalogue())->empty());
  // Laying fills them too, whoever forgot it.
  write(p.dir / "blocks/limits/block.ksl", "@block limits\nkind    leaf\norigin  shop:rate_limiter\n");
  CHECK(all(p.lay().blocks) == "data.prices\nlimits");
  p.clean();
  write(p.dir / "blocks/old/block.ksl", "@block old\nkind    leaf\norigin  shop:cach\n");
  const auto wrong = shop::fill_cards(p.dir.path(), catalogue());
  REQUIRE_FALSE(wrong);
  CHECK(has(wrong.error().message, "old: there is no node 'cach' (cache?)"));
  CHECK(has(all(p.lay().notes), "old: there is no node 'cach' (cache?)"));
}

TEST_CASE("fill: the new blocks of a change, everything else stays as it is") {
  const Project p("python");
  const auto s = p.schema();
  const std::string plain = "~ @block app\n+ call store:load\n+ @block store\n+ purpose stores\n+ kind leaf\n";
  CHECK(shop::fill_change(s, catalogue(), plain).value() == plain);
  const auto r = shop::fill_change(s, catalogue(), "~ @block app\n+ call cache:get\n+ @block cache\n+ origin shop:cache\n+ @block store\n+ purpose stores\n+ kind leaf\n+ fn load() -> text\n+ inv it stores\n");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->starts_with("~ @block app\n+ call cache:get\n+ @block cache\n+ purpose keeps what was computed"));
  CHECK(has(*r, "+ fn      size() -> int\n"));
  CHECK(r->ends_with("+ @block store\n+ purpose stores\n+ kind leaf\n+ fn load() -> text\n+ inv it stores\n"));
  p.apply(*r);
  p.clean_cards();
  // An empty line between the others says nothing.
  CHECK(shop::fill_change(s, catalogue(), "+ @block cache\n+\n+ origin shop:cache\n+ \n").value() == shop::fill_change(s, catalogue(), "+ @block cache\n+ origin shop:cache\n").value());
  // The error names the block.
  CHECK(has(shop::fill_change(s, catalogue(), "+ @block cache\n+ origin shop:nothing\n").error().message, "cache: there is no node 'nothing'"));
  // Code is there or will be: a block of the project does not become one of the shop.
  CHECK(has(shop::fill_change(s, catalogue(), "~ @block app\n+ origin shop:cache\n").error().message, "new block"));
}

TEST_CASE("fill: no model brings a node into imported code") {
  const Project p("python");
  p.block("old", "kind    leaf\nfiles   src/old.py\n");
  const auto s = p.schema();
  auto card = project::parse_block_text("@block cache\nkind    leaf\norigin  shop:cache\n", "cache/block.ksl");
  REQUIRE(card);
  const auto r = shop::fill_card(s, catalogue(), *card);
  REQUIRE_FALSE(r);
  CHECK(has(r.error().message, "karkas shop take cache --anyway"));
  // The card a person took so is whole: it is a change like any other.
  const auto plan = p.plan({"cache"}, {.into = "", .language = "", .users = {}, .anyway = true});
  p.apply(plan.diff);
  CHECK(shop::fill_card(p.schema(), catalogue(), *card));
}

TEST_CASE("propose: a change that names a node is stored whole") {
  const Project p("python");
  const std::string diff = "+ @block prices\n+ purpose keeps the prices of the last hour\n+ kind leaf\n+ origin shop:cache\n~ @block app\n+ call prices:get\n";
  CHECK(shop::check_proposal(p.dir.path(), diff));
  const auto c = shop::propose_change(p.dir.path(), "orchestrator T-0001", "prices are asked often", diff);
  REQUIRE_MESSAGE(c, (c ? "" : c.error().str()));
  CHECK(c->id == "C-0001");
  CHECK(c->from.value == "orchestrator T-0001");
  CHECK(std::ranges::any_of(c->diff, [](const auto& l) { return has(l.text, "there are never more entries than the limit"); }));
  // What the shop does not have, and what the cards do not allow, is said to whoever asks.
  const auto unknown = shop::check_proposal(p.dir.path(), "+ @block a\n+ kind leaf\n+ origin shop:cash\n");
  REQUIRE_FALSE(unknown);
  CHECK(has(unknown.error().message, "a: there is no node 'cash'"));
  const auto broken = shop::propose_change(p.dir.path(), "mcp", "x", "~ @block app\n+ call nobody:get\n");
  CHECK_FALSE(broken);
  CHECK_FALSE(shop::check_proposal(p.dir.path(), "no diff"));
}

TEST_CASE("offers: the nodes a project could take") {
  auto names = [](const Project& p) {
    std::set<std::string> out;
    for (const auto* n : shop::offers(p.schema(), catalogue())) out.insert(n->id);
    return out;
  };
  const Project python("python");
  CHECK(names(python).size() == 30);  // no kit, and data_table has no Python: a card takes one node
  python.apply(python.plan({"cache"}).diff);
  CHECK_FALSE(names(python).contains("cache"));
  const Project cpp("cpp");
  CHECK_FALSE(names(cpp).contains("passwords"));
  CHECK(names(cpp).contains("login"));
  const Project page("html css javascript");
  CHECK_FALSE(names(page).contains("save_file"));
  CHECK(names(page).contains("undo"));
  CHECK(names(page).contains("data_table"));
  CHECK(names(Project("auto", "")).size() == 31);  // the architect chooses the language with them
  CHECK(names(Project("rust")).empty());
  CHECK(names(Project("notes", "")).empty());
  const Project old("python");
  old.block("old", "kind    leaf\nfiles   src/old.py\n");
  CHECK(names(old).empty());
}

TEST_CASE("lay: the code, the tests, the words and the formula of an approved card") {
  const Project p("python");
  p.apply(p.plan({"cache"}).diff);
  const auto laid = p.lay();
  CHECK(laid.blocks == std::vector<std::string>{"cache"});
  CHECK(laid.files == std::vector<std::string>{"blocks/cache/cache.py", "blocks/cache/tests/unit/test_cache.py"});
  CHECK(all(laid.notes).empty());
  CHECK(has(shop::to_text(laid), "cache"));
  CHECK(read(p.dir / "blocks/cache/cache.py") == catalogue().find("cache")->files.at("python/cache.py"));
  const auto s = p.schema();
  const auto& b = *s.find("cache");
  REQUIRE(b.gives.size() == 4);
  CHECK(b.gives[1].claim.str() == "drops(oldest_entry) @full");
  CHECK(b.gives[1].evidence == std::vector<std::string>{"Cache.put", "Cache.get"});
  CHECK(b.gives[1].at.size() == 16);
  CHECK(b.parts.size() == 1);
  CHECK(b.parts[0].name == "cache");
  REQUIRE(b.proofs.size() == catalogue().find("cache")->block->proofs.size());
  CHECK(b.proofs[0].test == "blocks/cache/tests/unit/test_cache.py::CacheTest::test_cache_G1_a_value_that_was_put_comes_back");
  // The words with what they are kinds of, no others.
  CHECK(s.words.sub("oldest_entry", "kept_thing"));
  CHECK(s.words.find("expired") != nullptr);
  CHECK(s.words.find("session") == nullptr);
  p.clean();
  // Once.
  const auto again = p.lay();
  CHECK(again.blocks.empty());
  CHECK(shop::to_text(again).empty());
  // It belongs to the project now.
  write(p.dir / "blocks/cache/cache.py", "class Cache:\n    pass\n");
  CHECK(p.lay().files.empty());
}

TEST_CASE("lay: the code of a variant beside the tests of its language (ADR 0103)") {
  const Project p("python");
  shop::TakeOptions how;
  how.bases = {"sqlite"};
  const auto laid = p.take({"cache"}, how);
  CHECK(laid.files == std::vector<std::string>{"blocks/cache/cache.py", "blocks/cache/tests/unit/test_cache.py", "blocks/cache/tests/unit/test_cache_sqlite.py"});
  CHECK(all(laid.notes).empty());
  const auto& node = *catalogue().find("cache");
  CHECK(read(p.dir / "blocks/cache/cache.py") == node.files.at("python.sqlite/cache.py"));
  CHECK(read(p.dir / "blocks/cache/tests/unit/test_cache.py") == node.files.at("python/tests/unit/test_cache.py"));
  const auto s = p.schema();
  const auto& b = *s.find("cache");
  REQUIRE(b.gives.size() == 4);
  CHECK(b.gives[1].evidence == std::vector<std::string>{"Cache.put", "Cache.get"});
  CHECK(b.proofs[0].test == "blocks/cache/tests/unit/test_cache.py::CacheTest::test_cache_G1_a_value_that_was_put_comes_back");
  CHECK(b.gives[0].kill == doctest::Approx(node.kill("python.sqlite", 1)));
  p.clean();
  // The shop has no such code any more: that is said, nothing else is laid in its place.
  p.block("other", "kind    leaf\nthread  main\norigin  shop:undo@3 base=sqlite\nfn      go() -> void\ninv     it goes\n");
  const auto gone = p.lay();
  CHECK(gone.blocks.empty());
  CHECK(all(gone.notes) == "other: the library has no code of undo that stands on sqlite, its code has to be written");
}

TEST_CASE("take: another variant of a block that is there comes in its place, as long as nobody has changed the code (ADR 0103)") {
  const Project p("python");
  const auto& node = *catalogue().find("cache");
  const auto file = p.dir / "blocks/cache/cache.py", more = p.dir / "blocks/cache/tests/unit/test_cache_sqlite.py";
  const shop::TakeOptions sqlite{.bases = {"sqlite"}}, own{.language = "python"};
  (void)p.take({"cache"});
  p.block("app", "kind    entry\nthread  main\ncall    cache:get\n");
  CHECK(p.refusal({"cache"}) == "the project has it already: cache");
  CHECK(p.refusal({"cache"}, own) == "the project has it already: cache");

  const auto plan = p.plan({"cache"}, sqlite);
  CHECK(plan.diff ==
        "~ @block cache\n"
        "- origin  shop:cache@3\n"
        "- note    made with Cache(limit, ttl?, clock?)\n"
        "+ origin  shop:cache@3 base=sqlite\n"
        "+ note    made with Cache(limit, ttl?, clock?, path?)\n"
        "+ note    on SQLite: " + node.stands_on("sqlite")->text + "\n");
  CHECK(plan.blocks == std::vector<std::string>{"cache"});
  CHECK(all(plan.notes) == "cache: the code of python.sqlite in the place of python");
  p.apply(plan.diff);
  auto laid = p.lay();
  CHECK(laid.blocks == std::vector<std::string>{"cache"});
  CHECK(all(laid.notes) == "");
  CHECK(read(file) == node.files.at("python.sqlite/cache.py"));
  CHECK(std::filesystem::exists(more));
  auto s = p.schema();
  CHECK(s.find("cache")->gives.size() == 4);
  CHECK(s.find("cache")->gives[0].kill == doctest::Approx(node.kill("python.sqlite", 1)));  // the formula of this code
  p.clean("blocks/app");
  CHECK(p.lay().blocks.empty());

  // And back: the files only the other one had go with it.
  p.apply(p.plan({"cache"}, own).diff);
  (void)p.lay();
  CHECK(read(file) == node.files.at("python/cache.py"));
  CHECK_FALSE(std::filesystem::exists(more));
  s = p.schema();
  CHECK(s.find("cache")->origin.value == "shop:cache@3");
  CHECK(s.find("cache")->notes.size() == 2);  // nothing of the base is left
  p.clean("blocks/app");
}

TEST_CASE("take: code somebody has changed is not replaced by another variant") {
  const Project p("python");
  (void)p.take({"cache"});
  const auto file = p.dir / "blocks/cache/cache.py";
  const auto mine = read(file) + "\n# mine\n";
  write(file, mine);
  const std::string why = "cache: blocks/cache/cache.py was changed since it was taken. Its code belongs to the project now, nothing replaces it";
  CHECK(p.refusal({"cache"}, {.bases = {"sqlite"}}) == why);
  // Nor does a card that says so.
  const auto card = p.dir / "blocks/cache/block.ksl";
  write(card, base::replace_all(read(card), "origin  shop:cache@3", "origin  shop:cache@3 base=sqlite"));
  CHECK(p.lay().blocks.empty());
  CHECK(read(file) == mine);
  std::filesystem::remove(file);
  CHECK(has(p.refusal({"cache"}, {.language = "python"}), "cache: blocks/cache/cache.py is gone"));
}

TEST_CASE("take: another variant writes over no file of one's own") {
  const Project p("python");
  (void)p.take({"cache"});
  const auto file = p.dir / "blocks/cache/cache.py", mine = p.dir / "blocks/cache/tests/unit/test_cache_sqlite.py";
  const auto was = read(file);
  write(mine, "# mine\n");
  const std::string why = "cache: blocks/cache/tests/unit/test_cache_sqlite.py is there already and is not of the library: move it away first";
  CHECK(p.refusal({"cache"}, {.bases = {"sqlite"}}) == why);
  // Nor when the card says so.
  const auto card = p.dir / "blocks/cache/block.ksl";
  write(card, base::replace_all(read(card), "origin  shop:cache@3", "origin  shop:cache@3 base=sqlite"));
  const auto laid = p.lay();
  CHECK(laid.blocks.empty());
  CHECK(all(laid.notes) == why);
  CHECK(read(mine) == "# mine\n");
  CHECK(read(file) == was);
}

TEST_CASE("take: another variant of all that works together") {
  const Project p("javascript python");
  (void)p.take({"login"});
  const auto at_first = p.schema();
  CHECK(at_first.find("sessions")->origin.value == "shop:sessions@3 lang=javascript");
  const auto plan = p.plan({"login"}, {.language = "python", .bases = {"sqlite"}});
  CHECK(plan.blocks == std::vector<std::string>{"passwords", "sessions", "rate_limiter", "login"});
  p.apply(plan.diff);
  CHECK(p.lay().blocks.size() == 4);
  const auto s = p.schema();
  CHECK(s.find("login")->origin.value == "shop:login@3 lang=python takes=passwords,sessions,rate_limiter");
  CHECK(s.find("sessions")->origin.value == "shop:sessions@3 lang=python base=sqlite");
  CHECK_FALSE(std::filesystem::exists(p.dir / "blocks/login/login.js"));
  p.clean("blocks/app");
  // Only a base was named: who has no code on it keeps what it stands on, nobody asked to give that up.
  const Project safe("python");
  (void)safe.take({"login"}, {.bases = {"argon2"}});
  const auto kept = safe.plan({"login"}, {.bases = {"sqlite"}});
  CHECK(kept.blocks == std::vector<std::string>{"sessions", "rate_limiter"});
  CHECK(has(all(kept.notes), "login stands on no sqlite: with its own code"));
  CHECK(safe.plan({"login"}, {.language = "python", .bases = {"sqlite"}}).blocks == std::vector<std::string>{"passwords", "sessions", "rate_limiter"});
  // Beside something new what is there stays as it is.
  const auto beside = p.plan({"cache", "login"}, {.language = "javascript"});
  CHECK(beside.blocks == std::vector<std::string>{"cache"});
  CHECK(has(all(beside.notes), "login is there already"));
}

TEST_CASE("take: what another variant changes for the rest of the project is said") {
  const Project p("javascript python");
  (void)p.take({"cache"});
  p.block("data", "kind    group\n");
  p.block("web", "kind    leaf\nthread  main\ncall    cache:get\n");
  const auto python = p.plan({"cache"}, {.into = "data", .language = "python"});
  CHECK(all(python.notes) == "cache stays where it is\ncache: the code of python in the place of javascript, who calls it has to follow: web");
  // The same language: nobody has to. A block that is to call it gets the link once, and no block is made to start the program.
  std::filesystem::remove(p.dir / "blocks/app/block.ksl");
  p.block("jobs", "kind    leaf\nthread  main\n");
  const auto sqlite = p.plan({"cache"}, {.users = {"web", "jobs"}, .bases = {"sqlite"}});
  CHECK(sqlite.blocks == std::vector<std::string>{"cache"});
  CHECK(sqlite.notes.size() == 2);
  CHECK(has(all(sqlite.notes), "cache needs Node"));
  CHECK(has(all(sqlite.notes), "cache: the code of javascript.sqlite in the place of javascript"));
  CHECK(sqlite.diff.ends_with("~ @block jobs\n+ call    cache:get\n"));
  CHECK_FALSE(has(sqlite.diff, "@block web"));
}

TEST_CASE("take: another variant in another language leaves nothing of the first one") {
  const Project p("cpp python");
  (void)p.take({"cache"});
  const auto folder = p.dir / "blocks/cache";
  REQUIRE(std::filesystem::exists(folder / "api"));
  REQUIRE(project::StateStore(p.dir.path()).load()->frozen_api.contains("cache"));
  CHECK(p.refusal({"cache"}, {.bases = {"sqlite"}}) == "cache: no code that stands on sqlite, but in python: name the language");
  p.apply(p.plan({"cache"}, {.language = "python", .bases = {"sqlite"}}).diff);
  const auto laid = p.lay();
  CHECK(has(all(laid.notes), "cache: gone with its code of cpp: blocks/cache/api/"));
  for (const char* gone : {"api", "impl", "tests/contract"}) CHECK_FALSE_MESSAGE(std::filesystem::exists(folder / gone), gone);
  CHECK(std::filesystem::exists(folder / "cache.py"));
  CHECK_FALSE(project::StateStore(p.dir.path()).load()->frozen_api.contains("cache"));
  p.clean();
}

TEST_CASE("take: a block nobody has written yet takes the language that has code for it") {
  const Project p("cpp python");
  CHECK(p.take({"passwords"}, {.language = "cpp"}).blocks.empty());  // C++ was asked for: no Python comes for it
  CHECK(p.schema().find("passwords")->origin.value == "shop:passwords@2 lang=cpp");
  REQUIRE(has(p.schema().find("passwords")->invs[0].text, "(cases: "));
  CHECK(p.refusal({"passwords"}, {.bases = {"argon2"}}) == "passwords has no code in cpp");
  const auto plan = p.plan({"passwords"}, {.language = "python"});
  CHECK(all(plan.notes) == "passwords: the code of python, it had none");
  p.apply(plan.diff);
  CHECK(p.lay().blocks == std::vector<std::string>{"passwords"});
  const auto s = p.schema();
  const auto& b = *s.find("passwords");
  CHECK(b.origin.value == "shop:passwords@2 lang=python");
  CHECK_FALSE(has(b.invs[0].text, "(cases: "));
  CHECK(b.invs.size() == catalogue().find("passwords")->block->invs.size());
  CHECK(b.gives.size() == catalogue().find("passwords")->block->gives.size());
  p.clean();

  // Written here, it is the project's.
  const Project own("cpp python");
  (void)own.take({"passwords"}, {.language = "cpp"});
  write(own.dir / "blocks/passwords/impl/passwords.cpp", "int passwords() { return 1; }\n");
  CHECK(own.refusal({"passwords"}, {.language = "python"}) == "passwords: its code was written in this project, nothing replaces it");
}

TEST_CASE("take: ends of lines that git changed are no change of the code") {
  const Project p("python");
  (void)p.take({"cache"});
  const auto file = p.dir / "blocks/cache/cache.py";
  write(file, base::replace_all(read(file), "\n", "\r\n"));
  CHECK(p.plan({"cache"}, {.bases = {"sqlite"}}).blocks.size() == 1);
}

TEST_CASE("lay: a project that gets another language keeps the code its blocks have") {
  const Project p("python");
  (void)p.take({"cache"});
  write(p.dir / "project.ksl", "@project notes_app\nlang    javascript python\n");
  CHECK(p.lay().blocks.empty());
  CHECK(read(p.dir / "blocks/cache/cache.py") == catalogue().find("cache")->files.at("python/cache.py"));
}

TEST_CASE("lay: a block that was removed and is taken again finds the code of its other variant") {
  const Project p("python");
  (void)p.take({"cache"});
  const auto card = p.dir / "blocks/cache/block.ksl", file = p.dir / "blocks/cache/cache.py";
  std::filesystem::remove(card);
  CHECK(p.take({"cache"}, {.bases = {"sqlite"}}).blocks == std::vector<std::string>{"cache"});
  CHECK(read(file) == catalogue().find("cache")->files.at("python.sqlite/cache.py"));
  p.clean();
  // The same variant again: its code is there, its formula comes with it.
  std::filesystem::remove(card);
  CHECK(p.take({"cache"}, {.bases = {"sqlite"}}).blocks == std::vector<std::string>{"cache"});
  CHECK(p.schema().find("cache")->gives.size() == 4);
  // Code of somebody's own stays there: that is said before anything is proposed, of a card that names the node too.
  std::filesystem::remove(card);
  write(file, "class Cache:\n    pass\n");
  const std::string why = "blocks/cache/cache.py is there already and is not of the library: move it away, or take cache into another group";
  CHECK(p.refusal({"cache"}) == why);
  project::Block named;
  named.id = "cache";
  named.origin.value = "shop:cache";
  named.origin.set = true;
  const auto filled = shop::fill_card(p.schema(), catalogue(), named);
  REQUIRE_FALSE(filled);
  CHECK(filled.error().message == why);
}

TEST_CASE("lay: under a group, in place of the skeleton") {
  const Project p("python");
  p.block("data", "kind    group\n");
  p.apply(p.plan({"cache"}, {.into = "data", .language = "", .users = {}, .anyway = false}).diff);
  REQUIRE(edit::write_skel(p.schema(), "data.cache"));
  CHECK(has(read(p.dir / "blocks/data/cache/cache.py"), "karkas:skeleton"));
  CHECK(p.lay().blocks == std::vector<std::string>{"data.cache"});
  CHECK(has(read(p.dir / "blocks/data/cache/cache.py"), "class Cache"));
  p.clean();
}

TEST_CASE("lay: JavaScript as modules, for a page as a classic script") {
  const Project modules("javascript");
  CHECK(modules.take({"cache"}).files == std::vector<std::string>{"blocks/cache/cache.js", "blocks/cache/tests/unit/cache.test.js"});
  CHECK(has(read(modules.dir / "blocks/cache/cache.js"), "export class Cache"));
  CHECK(modules.schema().find("cache")->proofs[0].test == "blocks/cache/tests/unit/cache.test.js > cache.G1 a value that was put comes back");
  modules.clean();

  const Project page("html css javascript");
  page.block("data", "kind    group\n");
  const auto laid = page.take({"cache", "retry"}, {.into = "data", .language = "", .users = {"app"}, .anyway = false});
  CHECK(laid.blocks.size() == 2);
  const auto script = read(page.dir / "blocks/data/cache/cache.js");
  CHECK_FALSE(has(script, "export "));
  CHECK(has(script, "\nvar data_cache = (function () {\n"));
  CHECK(has(script, "\n  return { Cache: Cache };\n})();\n\nif (typeof module !== \"undefined\") module.exports = data_cache;\n"));
  const auto test = read(page.dir / "blocks/data/cache/tests/unit/cache.test.js");
  CHECK(has(test, "const test = require('node:test');\n"));
  CHECK(has(test, "const { Cache } = require('../../cache.js');\n"));
  CHECK_FALSE(test.ends_with("\n\n"));
  CHECK_FALSE(has(test, "import "));
  CHECK(page.schema().find("data.cache")->gives.size() == 4);
  page.clean();
  page.take({"data_table"});
  CHECK(has(read(page.dir / "blocks/data_table/tests/unit/data_table.test.js"), "const {} = require('./small_document.js');\n"));
  page.clean();
  CHECK(has(page.refusal({"data_table"}, {.into = "data", .language = {}, .users = {}, .anyway = false, .bases = {"react"}}), "data_table needs react, a page has none"));
  // A page has no files and no scrypt.
  CHECK(has(page.refusal({"save_file"}), "save_file needs node:fs, a page has none"));
}

TEST_CASE("lay: what helps the tests of a script is loaded by them the same way (ADR 0125)") {
  const test::TempDir nodes("helped");
  write(nodes / "words.ksl", "@words ours\ntype    picture_part \"a part of a picture\"\n");
  write(nodes / "dot/node.ksl", "@node dot\nru рисует\ngroup ours\n\n@block dot\npurpose draws\nkind leaf\nfn draw() -> text\ninv it is drawn\ngive dot.G1 computes(picture_part) ev=draw\nproof dot.G1 \"it is drawn\"\n");
  write(nodes / "dot/javascript/dot.js", "export function draw() {\n  return '.';\n}\n");
  write(nodes / "dot/javascript/tests/unit/dot.test.js", "import test from 'node:test';\nimport { same, MORE } from './help.js';\nimport { draw } from '../../dot.js';\n\ntest('dot.G1 it is drawn', () => same(draw(), '.'));\n");
  write(nodes / "dot/javascript/tests/unit/help.js", "export function same(a, b) {\n  if (a !== b) throw new Error('no');\n}\nexport const MORE = 1;\n");
  shop::Catalogue c;
  shop::add_folder(c, nodes.path());
  REQUIRE_MESSAGE(c.problems.empty(), all(c.problems));
  const Project page("html css javascript");
  const auto plan = shop::plan_take(page.schema(), c, {"dot"}, {});
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  page.apply(plan->diff);
  REQUIRE(shop::lay_code(page.dir.path(), c));
  CHECK(has(read(page.dir / "blocks/dot/tests/unit/dot.test.js"), "const { same, MORE } = require('./help.js');\n"));
  const auto help = read(page.dir / "blocks/dot/tests/unit/help.js");
  CHECK_FALSE(has(help, "export "));
  CHECK(help.ends_with("\nmodule.exports = { same: same, MORE: MORE };\n"));
  page.clean();
}

TEST_CASE("lay: a script keeps the shape of its code, also in a text of several lines (T-0029)") {
  const Project page("html css javascript");
  page.take({"data_table"});
  const auto script = read(page.dir / "blocks/data_table/data_table.js"), given = read(test::source_dir() / "templates/shop/data_table/javascript/data_table.js");
  const auto style = given.substr(given.find("const STYLE = `"), given.find("`;", given.find("const STYLE = `")) - given.find("const STYLE = `"));
  REQUIRE(base::contains(style, "\n"));
  CHECK(has(script, style));  // nothing is put into a text
  const auto body = given.substr(given.find("export function show("));
  std::string inside;
  for (const auto& part : std::views::split(std::string_view(body).substr(7), '\n')) {
    const std::string line(std::string_view(part.begin(), part.end()));
    inside += line.empty() ? "\n" : "  " + line + "\n";
  }
  CHECK_MESSAGE(has(script, std::string(base::trim(inside))), script);
  const auto test = read(page.dir / "blocks/data_table/tests/unit/small_document.js");
  CHECK(test == read(test::source_dir() / "templates/shop/data_table/javascript/tests/unit/small_document.js"));
  page.clean();
}

TEST_CASE("lay: C++ with its contract frozen") {
  const Project p("cpp");
  CHECK(p.take({"cache"}).files == std::vector<std::string>{"blocks/cache/api/cache.hpp", "blocks/cache/impl/cache.cpp", "blocks/cache/tests/contract/cache_test.cpp"});
  const auto s = p.schema();
  CHECK(s.find("cache")->gives[0].evidence == std::vector<std::string>{"Cache::get", "Cache::put", "Cache::remove"});
  CHECK(s.find("cache")->proofs[0].test == "cache/contract: cache.G1 a value that was put comes back");
  CHECK(project::StateStore(p.dir.path()).load()->frozen_api.contains("cache"));
  p.clean();
}

TEST_CASE("lay: a library from outside is linked by the build itself (ADR 0104)") {
  test::TempDir nodes("nodes");
  write(nodes / "words.ksl", "@words ours\ntype    picture_part \"something that is drawn\"\n");
  const auto node = [&](const std::string& id, const std::string& lines) {
    write(nodes / (id + "/node.ksl"), "@node " + id + "\nru рисует\ngroup ours\n" + lines + "\n@block " + id + "\npurpose draws\nkind leaf\nfn draw()\ninv it is drawn\ngive " + id +
                                          ".G1 computes(picture_part) ev=draw\nproof " + id + ".G1 \"it is drawn\"\n");
    write(nodes / (id + "/cpp/api/" + id + ".hpp"), "#pragma once\nnamespace " + id + " {\nvoid draw();\n}\n");
    write(nodes / (id + "/cpp/impl/" + id + ".cpp"), "#include \"" + id + ".hpp\"\nvoid " + id + "::draw() {}\n");
    write(nodes / (id + "/cpp/tests/contract/" + id + "_test.cpp"), "#include <doctest/doctest.h>\nTEST_CASE(\"" + id + ".G1 it is drawn\") {}\n");
  };
  node("lines", "link cpp SDL3 SDL3::SDL3\nlink cpp glm glm::glm\ninstall cpp SDL 3 (libsdl3-dev)\n");
  node("dots", "");
  shop::Catalogue c;
  shop::add_folder(c, nodes.path());
  REQUIRE_MESSAGE(c.problems.empty(), all(c.problems));
  const Project p("cpp");
  const auto take = [&](const std::string& id) {
    const auto plan = shop::plan_take(p.schema(), c, {id}, {});
    REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
    p.apply(plan->diff);
    REQUIRE(shop::lay_code(p.dir.path(), c));
  };
  take("dots");
  CHECK_FALSE(std::filesystem::exists(p.dir / "cmake/library.cmake"));
  take("lines");
  CHECK(read(p.dir / "cmake/library.cmake") ==
        "# Written by karkas when a block of the library comes: what these blocks are linked with (docs/adr/0104). Do not edit.\n"
        "if(TARGET lines)\n"
        "  find_package(SDL3 QUIET)\n"
        "  if(NOT SDL3_FOUND)\n"
        "    message(FATAL_ERROR \"the block lines needs SDL3: SDL 3 (libsdl3-dev)\")\n"
        "  endif()\n"
        "  target_link_libraries(lines PUBLIC SDL3::SDL3)\n"
        "  find_package(glm QUIET)\n"
        "  if(NOT glm_FOUND)\n"
        "    message(FATAL_ERROR \"the block lines needs glm: SDL 3 (libsdl3-dev)\")\n"
        "  endif()\n"
        "  target_link_libraries(lines PUBLIC glm::glm)\n"
        "endif()\n");
  // Nothing of it is left when the block is gone and another one comes.
  std::filesystem::remove_all(p.dir / "blocks/lines");
  std::filesystem::remove_all(p.dir / "blocks/dots");
  take("dots");
  CHECK_FALSE(std::filesystem::exists(p.dir / "cmake/library.cmake"));
}

TEST_CASE("lay: other folders of a project, and a node that is not in the shop any more") {
  const Project p("cpp");
  write(p.dir / "project.ksl", "@project notes_app\nlang    cpp\ndirs    api=include impl=src tests=checks\n");
  CHECK(p.take({"cache"}).files == std::vector<std::string>{"blocks/cache/checks/contract/cache_test.cpp", "blocks/cache/include/cache.hpp", "blocks/cache/src/cache.cpp"});
  p.block("gone", "kind    leaf\nthread  main\norigin  shop:gone@1\nfn      go() -> void\ninv     it goes\n");
  p.block("old", "kind    leaf\nthread  main\norigin  shop:undo@7\nfn      go() -> void\ninv     it goes\n");
  const auto laid = p.lay();
  CHECK(laid.blocks.empty());
  CHECK(has(all(laid.notes), "gone: the library has no block gone"));
  CHECK(has(all(laid.notes), "old: the library has version 3 of undo, the card names 7"));
}

TEST_CASE("lay: a word the project uses for something else stays, and it is said") {
  const Project p("python");
  write(p.dir / "words.ksl", "@words notes_app\n\ntype    row \"a line of the table\"\ntype    cached_value is=row \"a row kept in memory\"\n");
  const auto laid = p.take({"cache"});
  CHECK(has(all(laid.notes), "cached_value"));
  const auto s = p.schema();
  CHECK(s.words.sub("cached_value", "row"));
  CHECK(s.find("cache")->gives.size() == 4);  // said in the words of the project
  // A word of another sort cannot be used: the code comes, its formula does not.
  const Project q("python");
  write(q.dir / "words.ksl", "@words notes_app\n\ntype    expired \"a ticket nobody can use\"\n");
  const auto without = q.take({"cache"});
  CHECK(without.files.size() == 2);
  CHECK(has(all(without.notes), "its formula was not written"));
  CHECK(q.schema().find("cache")->gives.empty());
}

namespace {

// A library of two blocks in Python, "steps" and "pace" that takes it, whose files a test may bring to a new version.
struct Library {
  Library() {
    write(dir / "words.ksl", "@words ours\ntype    step_count \"how many steps were made\"\n");
    steps(1);
    pace("take steps\n");
  }
  void node(const std::string& id, int version, const std::string& lines, const std::string& more_card, const std::map<std::string, std::string>& files) const {
    std::filesystem::remove_all(dir / id);
    write(dir / (id + "/node.ksl"), "@node " + id + "\nru считает\ngroup ours\nversion " + std::to_string(version) + "\n" + lines + "\n@block " + id + "\npurpose counts\nkind leaf\nfn next(n) -> int\n" + more_card +
                                        "inv it counts\ngive " + id + ".G1 computes(step_count) ev=next\nproof " + id + ".G1 \"it counts\"\n");
    for (const auto& [path, text] : files) write(dir / id / path, text);
    write(dir / (id + "/python/tests/unit/test_" + id + ".py"), "def test_" + id + "_G1_it_counts():\n    assert True\n");
  }
  void steps(int version, const std::string& code = "def next(n):\n    return n + 1\n") const {
    const auto first = std::map<std::string, std::string>{{"python/steps.py", code}, {"python/old.py", "OLD = 1\n"}};
    const auto second = std::map<std::string, std::string>{{"python/steps.py", "def next(n):\n    return n + 2\n\n\ndef back(n):\n    return n - 2\n"}, {"python/fresh.py", "FRESH = 1\n"}};
    node("steps", version, "", version == 1 ? "" : "fn back(n) -> int\n", version == 1 ? first : second);
  }
  void pace(const std::string& lines) const { node("pace", 1, lines, "", {{"python/pace.py", "def next(n):\n    return n\n"}}); }
  [[nodiscard]] shop::Catalogue open() const {
    shop::Catalogue c;
    shop::add_folder(c, dir.path());
    REQUIRE_MESSAGE(c.problems.empty(), all(c.problems));
    return c;
  }
  test::TempDir dir{"library"};
};

shop::TakePlan planned(const Project& p, const shop::Catalogue& c, const std::vector<std::string>& nodes, const shop::TakeOptions& o = {}) {
  auto plan = shop::plan_take(p.schema(), c, nodes, o);
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  return std::move(*plan);
}
shop::Laid laid_by(const Project& p, const shop::Catalogue& c) {
  auto l = shop::lay_code(p.dir.path(), c);
  REQUIRE_MESSAGE(l, (l ? "" : l.error().str()));
  return std::move(*l);
}
shop::Laid took(const Project& p, const shop::Catalogue& c, const std::vector<std::string>& nodes, const shop::TakeOptions& o = {}) {
  p.apply(planned(p, c, nodes, o).diff);
  return laid_by(p, c);
}
std::string refused(const Project& p, const shop::Catalogue& c, const std::vector<std::string>& nodes, const shop::TakeOptions& o = {}) {
  const auto plan = shop::plan_take(p.schema(), c, nodes, o);
  REQUIRE_FALSE(plan);
  return plan.error().message;
}

const shop::TakeOptions kRenew{.renew = true};

}  // namespace

TEST_CASE("renew: a newer version comes in the place of the one nobody has changed, with its card and its files (ADR 0112)") {
  const Library library;
  const Project p("python");
  (void)took(p, library.open(), {"steps"});
  p.block("app", "kind    entry\nthread  main\ncall    steps:next\n");
  CHECK(refused(p, library.open(), {"steps"}, kRenew) == "steps is at the newest version of the library already");
  CHECK(refused(p, library.open(), {}, kRenew) == "every block is at the newest version of the library already");
  // A line the project wrote into the card stays, one the library gave goes with it.
  const auto card = p.dir / "blocks/steps/block.ksl";
  write(card, base::replace_all(read(card), "inv     it counts\n", "inv     it counts\ninv     ours\n"));

  library.steps(2);
  const auto c = library.open();
  CHECK(refused(p, c, {"steps"}) == "the project has it already: steps");  // only when it is asked for
  const auto plan = planned(p, c, {}, kRenew);
  CHECK(plan.blocks == std::vector<std::string>{"steps"});
  CHECK(all(plan.notes) == "steps: version 2 in the place of 1, run the tests of who calls it: app");
  CHECK(plan.diff == "~ @block steps\n- origin  shop:steps@1\n+ origin  shop:steps@2\n+ fn      back(n) -> int\n");
  p.apply(plan.diff);
  const auto laid = laid_by(p, c);
  CHECK(laid.blocks == std::vector<std::string>{"steps"});
  CHECK(all(laid.notes) == "steps: gone with its version 1: blocks/steps/old.py");
  CHECK(has(read(p.dir / "blocks/steps/steps.py"), "return n + 2"));
  CHECK(std::filesystem::exists(p.dir / "blocks/steps/fresh.py"));
  CHECK_FALSE(std::filesystem::exists(p.dir / "blocks/steps/old.py"));
  CHECK(has(read(card), "inv     ours\n"));
  CHECK(p.schema().find("steps")->gives.size() == 1);
  CHECK(laid_by(p, c).blocks.empty());
}

TEST_CASE("renew: code the project has changed stays, and that is said before anything is proposed") {
  const Library library;
  const Project p("python");
  (void)took(p, library.open(), {"steps", "pace"});
  const auto file = p.dir / "blocks/steps/steps.py";
  const auto mine = read(file) + "# mine\n";
  write(file, mine);
  library.steps(2);
  const std::string why = "steps: blocks/steps/steps.py was changed since it was taken. Its code belongs to the project now, nothing replaces it";
  CHECK(refused(p, library.open(), {"steps"}, kRenew) == why);
  CHECK(refused(p, library.open(), {}, kRenew) == why);
  // One of two: the other comes, this one is named.
  library.node("pace", 2, "take steps\n", "", {{"python/pace.py", "def next(n):\n    return n + 0\n"}});
  const auto plan = planned(p, library.open(), {}, kRenew);
  CHECK(plan.blocks == std::vector<std::string>{"pace"});
  CHECK(has(all(plan.notes), why));
  p.apply(plan.diff);
  (void)laid_by(p, library.open());
  CHECK(read(file) == mine);
  // A card somebody wrote the new version into by hand replaces nothing either.
  const auto card = p.dir / "blocks/steps/block.ksl";
  write(card, base::replace_all(read(card), "shop:steps@1", "shop:steps@2"));
  CHECK(laid_by(p, library.open()).blocks.empty());
  CHECK(read(file) == mine);
}

TEST_CASE("renew: ends of lines that git changed are no change, a project taken before there was a record has to be told") {
  const Library library;
  const Project p("python");
  (void)took(p, library.open(), {"steps"});
  const auto file = p.dir / "blocks/steps/steps.py";
  write(file, base::replace_all(read(file), "\n", "\r\n"));
  library.steps(2);
  CHECK(planned(p, library.open(), {"steps"}, kRenew).blocks == std::vector<std::string>{"steps"});
  std::filesystem::remove(p.dir / ".karkas/library.json");
  CHECK(refused(p, library.open(), {"steps"}, kRenew) == "steps: nothing says how version 1 looked, so nobody can tell whether its code was changed here: karkas shop renew steps --anyway replaces it all the same");
  write(file, "# mine\n");
  const auto change = shop::take(p.dir.path(), library.open(), {"steps"}, {.anyway = true, .renew = true}, "human");
  REQUIRE_MESSAGE(change, (change ? "" : change.error().str()));
  CHECK(change->blocks == std::vector<std::string>{"steps"});
  p.apply(planned(p, library.open(), {"steps"}, {.anyway = true, .renew = true}).diff);
  CHECK(laid_by(p, library.open()).blocks == std::vector<std::string>{"steps"});
  CHECK(has(read(file), "return n + 2"));
}

TEST_CASE("renew: a record is made for what was taken before, while the library still has that version") {
  const Library library;
  const Project p("python");
  (void)took(p, library.open(), {"steps"});
  std::filesystem::remove(p.dir / ".karkas/library.json");
  (void)laid_by(p, library.open());
  library.steps(2);
  CHECK(planned(p, library.open(), {"steps"}, kRenew).blocks == std::vector<std::string>{"steps"});
}

TEST_CASE("take: a block that needs a newer version of one that is there brings it, or says why it cannot come") {
  const Library library;
  const Project p("python");
  (void)took(p, library.open(), {"steps"});
  library.steps(2);
  library.pace("take steps@2\n");
  const auto c = library.open();
  const auto plan = planned(p, c, {"pace"});
  CHECK(plan.blocks == std::vector<std::string>{"steps", "pace"});
  CHECK(has(all(plan.notes), "steps: version 2 in the place of 1"));
  CHECK_FALSE(has(all(plan.notes), "steps is there already"));
  write(p.dir / "blocks/steps/steps.py", "def next(n):\n    return 7\n");
  CHECK(refused(p, c, {"pace"}) == "pace needs version 2 of steps. steps: blocks/steps/steps.py was changed since it was taken. Its code belongs to the project now, nothing replaces it");
}

TEST_CASE("tidy: what came along with a block goes when nothing needs it any more, what somebody asked for stays") {
  const Library library;
  const auto c = library.open();
  const Project p("python");
  p.apply(planned(p, c, {"pace"}).diff);
  const auto laid = laid_by(p, c);
  CHECK(laid.blocks.size() == 2);
  CHECK(has(read(p.dir / "blocks/steps/block.ksl"), "note    came with pace\n"));
  CHECK_FALSE(has(read(p.dir / "blocks/pace/block.ksl"), "came with"));
  CHECK(shop::idle(p.schema(), c).empty());
  p.apply("- @block pace\n");
  // Who took it is gone, but something of the project calls it.
  p.block("app", "kind    entry\nthread  main\ncall    steps:next\n");
  CHECK(shop::idle(p.schema(), c).empty());
  p.block("app", "kind    entry\nthread  main\n");
  CHECK(shop::idle(p.schema(), c) == std::vector<std::string>{"steps"});
  const auto gone = shop::tidy(p.dir.path(), c, "karkas");
  REQUIRE_MESSAGE(gone, (gone ? "" : gone.error().str()));
  CHECK(gone->blocks == std::vector<std::string>{"steps"});
  p.apply("- @block steps\n");
  const auto after = laid_by(p, c);
  CHECK(all(after.notes) == "steps: gone, nothing needed it: blocks/steps/old.py, blocks/steps/steps.py, blocks/steps/tests/unit/test_steps.py");
  CHECK_FALSE(std::filesystem::exists(p.dir / "blocks/steps"));
  // One a person asked for is never named.
  const Project q("python");
  (void)took(q, c, {"steps"});
  CHECK(shop::idle(q.schema(), c).empty());
  const auto nothing = shop::tidy(q.dir.path(), c, "karkas");
  REQUIRE_FALSE(nothing);
  CHECK(nothing.error().message == "nothing of the library is there without a use");
}

TEST_CASE("tidy: code somebody has changed is not taken away with the card") {
  const Library library;
  const auto c = library.open();
  const Project p("python");
  (void)took(p, c, {"pace"});
  const auto file = p.dir / "blocks/steps/steps.py";
  write(file, "def next(n):\n    return 7\n");
  p.apply("- @block pace\n- @block steps\n");
  (void)laid_by(p, c);
  CHECK(std::filesystem::exists(file));
}

TEST_CASE("tidy: a record that came with a project from somebody else takes no file from outside the folder of its block") {
  const Library library;
  const auto c = library.open();
  const Project p("python");
  (void)took(p, c, {"pace"});
  const auto outside = p.dir / "mine.py";
  std::filesystem::copy_file(p.dir / "blocks/steps/steps.py", outside);
  const auto record = p.dir / ".karkas/library.json";
  write(record, base::replace_all(read(record), "\"blocks/steps/steps.py\"", "\"blocks/steps/../../mine.py\""));
  p.apply("- @block pace\n- @block steps\n");
  (void)laid_by(p, c);
  CHECK(std::filesystem::exists(outside));
}

TEST_CASE("take: a block that guarantees what one of the project does already is named") {
  const Library library;
  const auto c = library.open();
  const Project p("python");
  (void)took(p, c, {"steps"});
  CHECK(has(all(planned(p, c, {"pace"}).notes), "steps guarantees the same as pace already: computes(step_count)"));
}

TEST_CASE("lay: every variant of every node, without a word from the check (ADR 0103)") {
  std::set<std::string> variants;
  for (const auto& n : catalogue().nodes) {
    for (const auto& v : n.variants()) {
      if (!shop::base_of(v).empty()) variants.insert(v);
    }
  }
  CHECK(variants == std::set<std::string>{"javascript.argon2", "javascript.react", "javascript.sqlite", "python.argon2", "python.sqlite"});
  for (const auto& v : variants) {
    INFO(v);
    const Project p(shop::language_of(v));
    shop::TakeOptions how;
    how.bases = {shop::base_of(v)};
    std::vector<std::string> nodes;
    for (const auto& n : catalogue().nodes) {
      if (std::ranges::contains(n.variants(), v)) nodes.push_back(n.id);
    }
    const auto laid = p.take(nodes, how);
    CHECK(laid.blocks.size() == nodes.size());
    CHECK(all(laid.notes) == "");
    p.clean();
    const auto s = p.schema();
    for (const auto& id : nodes) {
      INFO(id);
      CHECK(s.find(id)->origin.value == named(id) + " base=" + shop::base_of(v));
      CHECK(s.find(id)->gives.size() == catalogue().find(id)->block->gives.size());
      CHECK(s.find(id)->proofs.size() == catalogue().find(id)->block->proofs.size());
    }
  }
}

TEST_CASE("lay: every node of the shop in every language it has, without a word from the check") {
  for (const std::string lang : {"python", "javascript", "cpp", "html css javascript"}) {
    const Project p(lang);
    const std::string language = lang.ends_with("javascript") ? "javascript" : lang;
    std::vector<std::string> nodes;
    for (const auto& n : catalogue().nodes) {
      if (!n.block || n.files_of(language).empty()) continue;
      if (lang.starts_with("html") && !shop::plan_take(p.schema(), catalogue(), {n.id})) continue;
      nodes.push_back(n.id);
    }
    INFO(lang);
    CHECK(nodes.size() >= 22);
    const auto laid = p.take(nodes);
    CHECK(laid.blocks.size() == nodes.size());
    CHECK(all(laid.notes) == "");
    // No cryptography of our own: login works with passwords, whose C++ has to be written on a library.
    p.clean(lang == "cpp" ? "blocks/passwords: W D08" : "nothing");
    const auto s = p.schema();
    for (const auto& id : nodes) {
      INFO(id);
      CHECK(s.find(id)->gives.size() == catalogue().find(id)->block->gives.size());
      CHECK(s.find(id)->proofs.size() == catalogue().find(id)->block->proofs.size());
    }
  }
}

TEST_CASE("alone: a node lies in a project of its own with what it works with, and nothing else (ADR 0111)") {
  const test::TempDir at("alone");
  const auto wrong = shop::lay_alone(catalogue(), *catalogue().find("login"), {.language = "python"}, at.path() / "look");
  REQUIRE_MESSAGE(wrong, (wrong ? "" : wrong.error().str()));
  CHECK(wrong->empty());
  const auto s = project::load_schema(at.path() / "look");
  REQUIRE(s);
  for (const auto* id : {"login", "passwords", "sessions"}) CHECK_MESSAGE(s->find(id) != nullptr, id);
  for (const auto& b : s->blocks) CHECK_MESSAGE((b.kind == project::BlockKind::Entry || b.origin.value.starts_with("shop:")), b.id);  // the start of a new project
  CHECK_FALSE(std::filesystem::is_empty(at.path() / "look/blocks/login"));
}

namespace {

// What Karkas up to 0.5.0 made of a file it laid into a page: every line without its indentation, those of a script two spaces in, texts too.
std::string flat(const std::string& laid) {
  std::string out;
  bool script = false;
  for (const auto& part : std::views::split(std::string_view(laid), '\n')) {
    const std::string line(base::trim(std::string_view(part.begin(), part.end())));
    if (std::string_view(part.begin(), part.end()) == "})();") script = false;
    out += (script && !line.empty() ? "  " : "") + line + "\n";
    if (line.starts_with("var ") && line.ends_with(" = (function () {")) script = true;
  }
  out.pop_back();
  return out;
}

// A block in JavaScript of its own, with one function `made`, in as many versions as wanted.
struct Script {
  explicit Script(const std::string& code, const std::string& test = "import test from 'node:test';\nimport { made } from '../../dot.js';\n\ntest('dot.G1 it is drawn', () => {\n  made();\n});\n") {
    write(dir / "words.ksl", "@words ours\ntype    picture_part \"a part of a picture\"\n");
    give(1, code, test);
  }
  void give(int version, const std::string& code, const std::string& test) const {
    write(dir / "dot/node.ksl", "@node dot\nru рисует\ngroup ours\nversion " + std::to_string(version) +
                                    "\n\n@block dot\npurpose draws\nkind leaf\nfn made() -> text\ninv it is drawn\ngive dot.G1 computes(picture_part) ev=made\nproof dot.G1 \"it is drawn\"\n");
    write(dir / "dot/javascript/dot.js", code);
    write(dir / "dot/javascript/tests/unit/dot.test.js", test);
  }
  [[nodiscard]] shop::Catalogue open() const {
    shop::Catalogue c;
    shop::add_folder(c, dir.path());
    REQUIRE_MESSAGE(c.problems.empty(), all(c.problems));
    return c;
  }
  test::TempDir dir{"script"};
};

}  // namespace

TEST_CASE("lay: code that was laid flat by an older Karkas is still the library's (T-0029)") {
  for (const std::string id : {"cache", "data_table"}) {  // the second one has a text of several lines
    CAPTURE(id);
    const Project page("html css javascript");
    page.take({id});
    const auto file = page.dir / ("blocks/" + id + "/" + id + ".js"), test = page.dir / ("blocks/" + id + "/tests/unit/" + id + ".test.js");
    for (const auto& f : {file, test}) write(f, flat(read(f)));
    if (id == "data_table") {
      const auto help = page.dir / "blocks/data_table/tests/unit/small_document.js";
      write(help, flat(read(help)));
    }
    const auto card = page.dir / ("blocks/" + id + "/block.ksl");
    std::filesystem::remove(card);  // the card is gone, its code lies there
    page.apply(page.plan({id}).diff);
    CHECK(page.schema().find(id) != nullptr);
    write(file, read(file) + "// mine\n");
    std::filesystem::remove(card);
    CHECK(has(page.refusal({id}), "is there already and is not of the library"));
  }
}

TEST_CASE("lay: flat code nobody wrote down is recorded as it stands, so a newer version can come (T-0029)") {
  const Script library("export function made() {\n  return 1;\n}\n");
  const Project page("html css javascript");
  (void)took(page, library.open(), {"dot"});
  const auto file = page.dir / "blocks/dot/dot.js", test = page.dir / "blocks/dot/tests/unit/dot.test.js";
  for (const auto& f : {file, test}) write(f, flat(read(f)));
  REQUIRE(std::filesystem::remove(page.dir / ".karkas/library.json"));
  (void)laid_by(page, library.open());
  REQUIRE(std::filesystem::exists(page.dir / ".karkas/library.json"));
  library.give(2, "export function made() {\n  return 2;\n}\n", "import test from 'node:test';\n\ntest('dot.G1 it is drawn', () => {});\n");
  (void)took(page, library.open(), {"dot"}, kRenew);
  CHECK(has(read(file), "\n    return 2;\n"));
}

TEST_CASE("lay: what a script shows is turned however it is written, a text is left alone (T-0029)") {
  const std::string html = "const html = {\n  text(x) {\n    return `<p>${String(x).replace(/\"/g, '&quot;')}</p>`;\n  },\n};\n";
  const std::string text = "const HOW = `\nexport function no() {}\n  import x from './x.js';\n`;\nconst LINE = 'one \\\n  two';\nconst plain = (s) => s.replace(/`/g, '~');\n";
  const Script library(html + text + "  export const more = 1;\nexport function made() {\n  return html.text(HOW + LINE + plain('`'));\n}\n",
                       "import test from 'node:test';\n  import { made } from '../../dot.js'; \nconst HOW = `\nimport x from './x.js';\nexport function no() {}\n`;\n\ntest('dot.G1 it is drawn', () => {\n  made(HOW);\n});\n");
  const Project page("html css javascript");
  (void)took(page, library.open(), {"dot"});
  const auto script = read(page.dir / "blocks/dot/dot.js"), test = read(page.dir / "blocks/dot/tests/unit/dot.test.js");
  CHECK_MESSAGE(has(script, "\n    const more = 1;\n  function made() {\n    return html.text("), script);
  CHECK(has(script, "`\nexport function no() {}\n  import x from './x.js';\n`;"));
  CHECK(has(script, "'one \\\n  two';"));
  CHECK(has(script, "return { more: more, made: made };"));
  CHECK_MESSAGE(has(test, "\n  const { made } = require('../../dot.js');\nconst HOW = `\nimport x from './x.js';\nexport function no() {}\n`;\n"), test);
  CHECK_FALSE(has(test, "module.exports"));
}

TEST_CASE("lay: a text over the ends of lines of Windows is left alone too (T-0029)") {
  const Script library("const LINE = 'one \\\r\n  two';\r\nconst HOW = `\r\n  three\r\n`;\r\nexport function made() {\r\n  return LINE + HOW;\r\n}\r\n");
  const Project page("html css javascript");
  (void)took(page, library.open(), {"dot"});
  const auto script = base::replace_all(read(page.dir / "blocks/dot/dot.js"), "\r", "");
  CHECK_MESSAGE(has(script, "'one \\\n  two';"), script);
  CHECK_MESSAGE(has(script, "`\n  three\n`;"), script);
}

#ifndef _WIN32  // a name is made of letters there, not of bytes
TEST_CASE("lay: a file whose name is no UTF-8 in a block of one's own (T-0035)") {
  const Project p("python");
  const auto lib = p.dir / "lib";
  std::error_code ec;
  std::filesystem::create_directories(lib, ec);
  std::filesystem::copy(test::source_dir() / "templates/shop/cache", lib / "cache", std::filesystem::copy_options::recursive);
  {
    std::ofstream f(lib / "cache/python/caf\xe9.py");
    if (!f) return;  // this system takes no such name
    f << "def more():\n    return 1\n";
  }
  auto c = shop::dictionary();
  shop::add_folder(c, lib);
  REQUIRE(c.find("cache") != nullptr);
  const auto plan = shop::plan_take(p.schema(), c, {"cache"}, {});
  REQUIRE_MESSAGE(plan, (plan ? "" : plan.error().str()));
  p.apply(plan->diff);
  for (int i = 0; i < 2; ++i) {  // and once more, what was brought being there
    const auto l = shop::lay_code(p.dir.path(), c);
    REQUIRE_MESSAGE(l, (l ? "" : l.error().str()));
  }
  CHECK(has(read(p.dir / "blocks/cache/caf\xe9.py"), "def more"));
}
#endif

#ifndef _WIN32  // a name is made of letters there, not of bytes
TEST_CASE("renew: files whose names are no UTF-8 are found again by the record (T-0035)") {
  const Library library;
  const auto write_all = [&](const std::string& code) {
    for (const auto* name : {"caf\xe9.py", "caf\xea.py", "100%e9.py"}) {
      std::ofstream f(library.dir / "steps/python" / name);
      if (!f) return false;  // this system takes no such name
      f << code;
    }
    return true;
  };
  if (!write_all("def more():\n    return 1\n")) return;
  const Project p("python");
  (void)took(p, library.open(), {"steps"});
  library.steps(2);
  REQUIRE(write_all("def more():\n    return 2\n"));
  const auto c = library.open();
  p.apply(planned(p, c, {}, kRenew).diff);
  CHECK(laid_by(p, c).blocks == std::vector<std::string>{"steps"});
  for (const auto* name : {"caf\xe9.py", "caf\xea.py", "100%e9.py"}) CHECK(has(read(p.dir / "blocks/steps" / name), "return 2"));
}
#endif
