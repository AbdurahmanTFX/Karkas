// The nodes of the shop on the way of a new project (docs/adr/0096): the architect may take them, the program brings their code, and
// nobody is paid to write it again.
#include <algorithm>
#include <filesystem>
#include <string>

#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"
#include "kk/project/validate.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/taking.hpp"
#include "kk/test/project_setup.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;

namespace {

struct Prices : Setup {
  explicit Prices(const std::string& lang) { write(d / "project.ksl", "@project prices\nlang    " + lang + "\n"); }
  void writes_card(const std::string& id, const std::string& lines) { model.tool("write_card", {{"block", id}, {"ksl", "@block " + id + "\n" + lines}}); }
  void done() { model.tool("report", {{"status", "done"}, {"summary", "the cards"}}); }
  [[nodiscard]] std::string card_of(const std::string& id) const { return read(d / ("blocks/" + base::replace_all(id, ".", "/") + "/block.ksl")); }
  [[nodiscard]] bool has(const std::string& path) const { return std::filesystem::exists(d / path); }
  // What the tool said to the last call but `back` ones.
  std::string answer(std::size_t call) { return model.calls.at(call + 1).req.messages.back().content.back().text; }
  void no_errors() const {
    const auto s = project::load_schema(d.path());
    REQUIRE(s);
    for (const auto& i : project::check_schema(*s)) {
      if (i.severity == 'E') FAIL_CHECK(i.str());
    }
  }
};

bool contains(const std::string& text, const std::string& what) { return base::contains(text, what); }

}  // namespace

TEST_CASE("shop: the library is brought up to date before the architect is offered its blocks (ADR 0118)") {
  Prices g("python");
  const auto store = g.d / "library";
  const test::Env there("KARKAS_LIBRARY", store.string());
  int looks = 0;
  g.library = [&] {
    std::filesystem::create_directories(store / "blocks");
    if (++looks == 1) std::filesystem::copy(KK_SOURCE_DIR "/templates/shop/cache", store / "blocks/cache", std::filesystem::copy_options::recursive);
  };
  g.writes_card("app", "purpose asks the prices\nkind    entry\nthread  main\n");
  g.done();
  REQUIRE(g.start().design("shows the price of fuel, asks for it seldom"));
  CHECK(looks > 0);
  CHECK_MESSAGE(contains(g.sent(0), "\n- cache: "), g.sent(0));
}

TEST_CASE("shop: a design takes a node, its code comes with the approval and only the rest is written (ADR 0096)") {
  Prices g("python");
  g.writes_card("app", "purpose asks the prices\nkind    entry\nthread  main\n");
  g.writes_card("prices", "purpose keeps the prices of the last hour\nkind    leaf\norigin  shop:cache\n");
  g.writes_card("app", "purpose asks the prices\nkind    entry\nthread  main\ncall    prices:get\n");
  g.done();
  const auto r = g.start().design("shows the price of fuel, asks for it seldom");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto asked = g.sent(0);
  CHECK_MESSAGE(contains(asked, "`origin shop:<node>`"), asked);
  CHECK_MESSAGE(contains(asked, "\n- cache: "), asked);
  CHECK_FALSE(contains(asked, "lang=python"));
  // The architect said which node and what for, the program the rest.
  CHECK_MESSAGE(contains(g.card_of("prices"), "fn      get(key) -> value\n"), g.card_of("prices"));
  CHECK_MESSAGE(contains(g.card_of("prices"), "origin  shop:cache@2\n"), g.card_of("prices"));
  CHECK_MESSAGE(contains(g.card_of("prices"), "purpose keeps the prices of the last hour\n"), g.card_of("prices"));
  CHECK_FALSE(g.has("blocks/prices/cache.py"));  // nobody has approved it yet
  g.no_errors();

  const auto a = g.engine->approve("L0");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK_MESSAGE(contains(*a, "from the library: prices\n"), *a);
  CHECK(g.has("blocks/prices/cache.py"));
  CHECK(g.has("blocks/prices/tests/unit/test_cache.py"));
  CHECK_FALSE(g.has("blocks/prices/prices.py"));  // no starter file beside it
  CHECK(g.has("blocks/app/main.py"));

  g.tests.check_fn = states({whole()});
  g.model.tool("write_file", {{"path", "main.py"}, {"content", "from cache import Cache\n\nprint(Cache(10).get(\"fuel\"))\n"}});
  g.model.tool("report", report("done"));
  const auto before = g.model.calls.size();
  const auto i = g.engine->implement("all");
  REQUIRE_MESSAGE(i, (i ? "" : i.error().str()));
  CHECK_MESSAGE(g.model.calls.size() == before + 2, *i);
  CHECK_MESSAGE(contains(g.sent(before), "class Cache"), g.sent(before));  // the one who calls it reads its code
}

TEST_CASE("shop: in C++ no architect writes the api of a node and no worker its code (ADR 0096)") {
  Prices g("cpp");
  g.writes_card("app", "purpose asks the prices\nkind    entry\nthread  main\n");
  g.writes_card("prices", "purpose keeps the prices of the last hour\nkind    leaf\norigin  shop:cache\n");
  g.writes_card("net", "purpose talks to the server\nkind    group\n");
  g.done();
  const auto r = g.start().design("shows the price of fuel, asks for it seldom");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  const auto a = g.engine->approve("L0");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK_MESSAGE(contains(*a, "from the library: prices\n"), *a);
  CHECK(g.has("blocks/prices/api/cache.hpp"));
  CHECK(g.has("blocks/prices/tests/contract/cache_test.cpp"));

  // The group gets a node and a block of its own: the api of that one alone is written.
  const auto before = g.model.calls.size();
  g.writes_card("net.limits", "purpose asks the server ten times a minute at most\nkind    leaf\norigin  shop:rate_limiter\n");
  g.writes_card("net.client", "purpose asks the server\nkind    leaf\nthread  main\nfn      ask(name) -> int\ncall    net.limits:take\ninv     asks\n");
  g.model.tool("write_api", {{"block", "net.client"}, {"file", "client.hpp"}, {"code", "#pragma once\n#include <string>\nint ask(const std::string& name);\n"}});
  g.done();
  const auto x = g.engine->expand("all", true);
  REQUIRE_MESSAGE(x, (x ? "" : x.error().str()));
  CHECK_MESSAGE(g.model.calls.size() == before + 4, *x);
  CHECK_MESSAGE(contains(*x, "from the library: net.limits\n"), *x);
  CHECK(g.has("blocks/net/limits/api/rate_limiter.hpp"));
  const auto f = g.engine->approve("api");
  REQUIRE_MESSAGE(f, (f ? "" : f.error().str()));
  CHECK_MESSAGE(contains(*f, "api frozen for 3 blocks"), *f);

  // A tester and a worker for net.client, the composer for app, nobody for the nodes.
  g.cfg.tester_on = false;
  g.start();
  const auto then = g.model.calls.size();
  g.model.tool("write_file", {{"path", "impl/client.cpp"}, {"content", "#include \"client.hpp\"\nint ask(const std::string& name) { return static_cast<int>(name.size()); }\n"}});
  g.model.tool("report", report("done"));
  g.model.tool("write_file", {{"path", "impl/compose.cpp"}, {"content", "#include \"client.hpp\"\nint main() { return ask(\"\"); }\n"}});
  g.model.tool("report", report("done"));
  const auto i = g.engine->implement("all");
  REQUIRE_MESSAGE(i, (i ? "" : i.error().str()));
  for (const char* node : {"prices", "net.limits"}) CHECK_MESSAGE(!contains(*i, std::string("worker ") + node), *i);
  CHECK_MESSAGE(contains(*i, "worker net.client"), *i);
  for (std::size_t c = then; c < g.model.calls.size(); ++c) CHECK_FALSE(contains(g.sent(c), "@view prices "));
}

TEST_CASE("shop: a change of a ticket names a node and is stored whole, the approval brings the code (ADR 0096)") {
  Prices g("python");
  g.card("app", "kind entry\nthread main\n");
  write(g.d / "blocks/app/app.py", "print(1)\n");
  g.model.tool("propose_change", {{"reason", "prices are asked often"}, {"diff", "+ @block prices\n+ purpose keeps prices\n+ kind leaf\n+ origin shop:cash\n~ @block app\n+ call prices:get\n"}});
  g.model.tool("propose_change", {{"reason", "prices are asked often"}, {"diff", "+ @block prices\n+ purpose keeps prices\n+ kind leaf\n+ origin shop:cache\n~ @block app\n+ call prices:get\n"}});
  const auto r = g.start().task("ask for the prices once an hour");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE_MESSAGE(g.model.calls.size() == 2, *r);
  CHECK_MESSAGE(contains(g.answer(0), "there is no node 'cash'"), g.answer(0));
  const auto change = read(g.d / ".karkas/changes/C-0001.ksl");
  CHECK_MESSAGE(contains(change, "+ fn      get(key) -> value"), change);
  CHECK_FALSE(g.has("blocks/prices/cache.py"));
  const auto a = g.engine->approve("C-0001");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK_MESSAGE(contains(*a, "from the library: prices\n"), *a);
  CHECK(g.has("blocks/prices/cache.py"));
  CHECK_FALSE(g.has("blocks/prices/prices.py"));
  g.no_errors();
}

TEST_CASE("shop: a node approved in C++ needs no architect any more (ADR 0096)") {
  Prices g("cpp");
  g.card("app", "kind entry\nthread main\n");
  g.model.tool("propose_change", {{"reason", "often"}, {"diff", "+ @block cache\n+ kind leaf\n+ origin shop:cache\n~ @block app\n+ call cache:get\n"}});
  REQUIRE(g.start().task("ask for the prices once an hour"));
  const auto a = g.engine->approve("C-0001");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK(g.has("blocks/cache/impl/cache.cpp"));
  CHECK_FALSE_MESSAGE(contains(*a, "karkas expand cache"), *a);
  CHECK_FALSE_MESSAGE(contains(*a, "existing code"), *a);
  CHECK(project::StateStore(g.d.path()).load()->frozen_api.contains("cache"));
}

TEST_CASE("shop: beside C++ a block of the library in another language is finished too, nobody is asked for its headers (ADR 0103)") {
  Prices g("cpp python");
  g.card("app", "kind entry\nthread main\n");
  g.model.tool("propose_change", {{"reason", "often"}, {"diff", "+ @block cache\n+ kind leaf\n+ origin shop:cache lang=python\n"}});
  REQUIRE(g.start().task("ask for the prices once an hour"));
  const auto a = g.engine->approve("C-0001");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK(g.has("blocks/cache/cache.py"));
  CHECK_FALSE_MESSAGE(contains(*a, "karkas expand cache"), *a);
  const auto before = g.model.calls.size();
  const auto x = g.engine->expand("all", true);
  REQUIRE_MESSAGE(x, (x ? "" : x.error().str()));
  CHECK_MESSAGE(g.model.calls.size() == before, *x);
  REQUIRE(g.engine->approve("api"));
  const auto i = g.engine->implement("cache");
  REQUIRE_MESSAGE(i, (i ? "" : i.error().str()));
  CHECK_MESSAGE(g.model.calls.size() == before, *i);
}

TEST_CASE("shop: another variant of a block comes with the approval, no architect is sent to its headers (ADR 0103)") {
  Prices g("cpp python");
  g.card("app", "kind entry\nthread main\n");
  g.model.tool("propose_change", {{"reason", "often"}, {"diff", "+ @block cache\n+ kind leaf\n+ origin shop:cache lang=cpp\n"}});
  REQUIRE(g.start().task("ask for the prices once an hour"));
  REQUIRE(g.engine->approve("C-0001"));
  REQUIRE(g.has("blocks/cache/api/cache.hpp"));
  const auto other = shop::take(g.d.path(), shop::open_shop({}, {}), {"cache"}, {.language = "python", .bases = {"sqlite"}}, "human");
  REQUIRE_MESSAGE(other, (other ? "" : other.error().str()));
  const auto a = g.engine->approve(other->change.id);
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK_MESSAGE(contains(*a, "from the library: cache\n"), *a);
  CHECK_FALSE_MESSAGE(contains(*a, "karkas expand cache"), *a);
  CHECK(g.has("blocks/cache/cache.py"));
  CHECK_FALSE(g.has("blocks/cache/api"));
  CHECK_FALSE(project::StateStore(g.d.path()).load()->frozen_api.contains("cache"));
}

TEST_CASE("shop: a project with imported code is told of no node and gets none from a model (ADR 0096)") {
  Prices g("python");
  g.card("app", "kind entry\nthread main\n");
  g.card("old", "kind leaf\nfiles src/old.py\n");
  write(g.d / "src/old.py", "def ask():\n    return 1\n");
  g.writes_card("prices", "purpose keeps prices\nkind    leaf\norigin  shop:cache\n");
  g.done();
  const auto r = g.start().design("shows the price of fuel");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_FALSE(contains(g.sent(0), "origin shop:"));
  CHECK_MESSAGE(contains(g.answer(0), "karkas shop take cache --anyway"), g.answer(0));
  CHECK_FALSE(g.has("blocks/prices/block.ksl"));
}

TEST_CASE("shop: a project whose language is open names it with the node (ADR 0096)") {
  Prices g("auto");
  g.writes_card("app", "purpose asks the prices\nkind    entry\nthread  main\n");
  g.writes_card("prices", "purpose keeps prices\nkind    leaf\norigin  shop:cache\n");
  g.writes_card("prices", "purpose keeps prices\nkind    leaf\norigin  shop:cache lang=python\n");
  g.done();
  const auto r = g.start().design("shows the price of fuel");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK_MESSAGE(contains(g.sent(0), "lang=python"), g.sent(0));
  CHECK_MESSAGE(contains(g.answer(1), "name the language"), g.answer(1));
  REQUIRE(g.engine->approve("L0"));
  CHECK(g.has("blocks/prices/cache.py"));
}

TEST_CASE("shop: a card a person wrote gets the rest when it is approved, a wrong name is said (ADR 0096)") {
  Prices g("python");
  g.card("app", "kind entry\nthread main\ncall prices:get\n");
  write(g.d / "blocks/prices/block.ksl", "@block prices\npurpose keeps prices\nkind    leaf\norigin  shop:cach\n");
  const auto wrong = g.start().approve("L0");
  REQUIRE_FALSE(wrong);
  CHECK_MESSAGE(contains(wrong.error().message, "prices: there is no node 'cach' (cache?)"), wrong.error().message);
  write(g.d / "blocks/prices/block.ksl", "@block prices\npurpose keeps prices\nkind    leaf\norigin  shop:cache\n");
  const auto a = g.engine->approve("L0");
  REQUIRE_MESSAGE(a, (a ? "" : a.error().str()));
  CHECK_MESSAGE(contains(g.card_of("prices"), "fn      get(key) -> value\n"), g.card_of("prices"));
  CHECK(g.has("blocks/prices/cache.py"));
}

TEST_CASE("shop: the architect of one leaf is told of no node (ADR 0096)") {
  Prices g("cpp");
  g.card("app", "kind entry\nthread main\n");
  g.card("net", "kind group\n");
  g.card("net.client", "kind leaf\nthread main\nfn ask(name) -> int\ninv asks\n");
  g.model.tool("report", {{"status", "failed"}});
  REQUIRE(g.start().expand("net.client", false));
  CHECK_FALSE(contains(g.sent(0), "origin shop:"));
  g.model.tool("report", {{"status", "failed"}});
  REQUIRE(g.engine->expand("net", false));
  CHECK(contains(g.sent(1), "origin shop:"));
}
