// A model looks through the library for a described block (docs/adr/0103): what it reads, and what of its answer the program takes.
#include <string>
#include <vector>

#include "kk/agents/advice.hpp"
#include "kk/base/text.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/wanted.hpp"
#include "kk/test/project_setup.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using namespace kk::test;
using base::contains;

namespace {

struct Library : Setup {
  shop::Catalogue shelves = shop::open_shop({}, {});
  Library() { write(d / "project.ksl", "@project pages\nlang    python\n"); }
  void names(const json& blocks, const std::string& missing = {}) {
    json answer = {{"blocks", blocks}};
    if (!missing.empty()) answer["missing"] = missing;
    model.tool("blocks", answer);
  }
  Result<agents::Advised> ask(const shop::Wanted& w, const std::string& language = {}) { return start().advise(shelves, w, language); }
};

}  // namespace

TEST_CASE("librarian: a model reads what the blocks do and names those that fit, each with its reason (ADR 0103)") {
  Library g;
  g.names({{{"block", "cache"}, {"base", "sqlite"}, {"why", "keeps pages for a while"}, {"lacks", "no limit in bytes"}}, {{"block", "save_file"}, {"why", "writes them"}}});
  const auto r = g.ask({.words = "remember pages over a restart", .functions = {"get(url)"}, .gives = {"never more than 100 MB"}});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  REQUIRE(r->blocks.size() == 2);
  CHECK(r->blocks[0].node == "cache");
  CHECK(r->blocks[0].base == "sqlite");
  CHECK(r->blocks[0].why == "keeps pages for a while");
  CHECK(r->blocks[0].lacks == "no limit in bytes");
  CHECK(r->blocks[1].base.empty());
  CHECK(r->missing.empty());

  REQUIRE(g.model.calls.size() == 1);
  CHECK(g.model.calls[0].tier == "cheap");
  CHECK(contains(g.model.calls[0].req.meta_json, "librarian"));
  const auto sent = g.sent(0);
  for (const char* part : {"remember pages over a restart", "functions: get(url)", "- never more than 100 MB", "- cache: keeps what was computed", "put(key, value) -> void",
                           "there are never more entries than the limit", "on sqlite: ", "- web_service: ", "brings: ", "the language of the description"}) {
    CAPTURE(part);
    CHECK(contains(sent, part));
  }
  CHECK_FALSE(contains(sent, "class Cache"));  // no code
}

TEST_CASE("librarian: what is not in the library, or not on that base, goes back") {
  Library g;
  g.names({{{"block", "hyper_cache"}, {"why", "x"}}});
  g.names({{{"block", "cache"}, {"base", "redis"}, {"why", "x"}}, {{"block", "undo"}, {"base", "sqlite"}, {"why", "y"}}});
  g.names({{{"block", "cache"}}});
  const auto r = g.ask({.words = "remember pages"});
  REQUIRE_FALSE(r);
  REQUIRE(g.model.calls.size() == 3);
  CHECK(contains(g.sent(1), "'hyper_cache' is none of the blocks"));
  CHECK(contains(g.sent(2), "cache has no code on 'redis', there is some on sqlite"));
  CHECK(contains(g.sent(2), "undo has no code on 'sqlite': leave base out"));
  CHECK(contains(r.error().message, "say why cache fits"));

  Library h;
  json many = json::array();
  for (const char* id : {"cache", "undo", "retry", "login", "pager", "outbox"}) many.push_back({{"block", id}, {"why", "x"}});
  h.names(many);
  h.names({{{"block", "cache"}, {"why", "x"}}, {{"block", "cache"}, {"why", "y"}}});
  h.names({{{"block", "cache"}, {"why", "x"}}});
  REQUIRE(h.ask({.words = "remember pages"}));
  CHECK(contains(h.sent(1), "6 blocks: name the 5 that fit best"));
  CHECK(contains(h.sent(2), "cache is named twice"));
}

TEST_CASE("librarian: no block fits, and that is an answer when it says what is missing") {
  Library g;
  g.names(json::array());
  g.names(json::array(), "it would have to draw maps");
  const auto r = g.ask({.words = "draw a map of the city"}, "Russian");
  REQUIRE(r);
  CHECK(r->blocks.empty());
  CHECK(r->missing == "it would have to draw maps");
  CHECK(contains(g.sent(0), "missing in Russian"));
  CHECK(contains(g.sent(1), "say in missing"));
}

TEST_CASE("librarian: what the filter leaves out no model reads about, its base is the one that is taken") {
  Library g;
  g.names({{{"block", "cache"}, {"why", "it remembers"}}});  // there is such a block, but the model knows nothing of it
  g.names({{{"block", "sessions"}, {"why", "x"}}});
  const auto r = g.ask({.words = "remember who signed in", .filter = {.group = "web", .language = "python", .base = "sqlite"}});
  REQUIRE(r);
  CHECK(r->blocks.at(0).base == "sqlite");
  CHECK(contains(g.sent(0), "- sessions: "));
  CHECK_FALSE(contains(g.sent(0), "- cache: "));
  CHECK_FALSE(contains(g.sent(0), "- router: "));
  CHECK(contains(g.sent(1), "'cache' is none of the blocks you were given"));

  // Nothing described or nothing left: nobody is asked.
  const auto before = g.model.calls.size();
  CHECK_FALSE(g.ask({}));
  CHECK_FALSE(g.ask({.filter = {.group = "web"}}));
  CHECK_FALSE(g.ask({.words = "remember", .filter = {.language = "rust"}}));
  CHECK(g.model.calls.size() == before);
}
