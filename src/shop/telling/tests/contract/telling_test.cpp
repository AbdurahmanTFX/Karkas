// What the shop says of itself (docs/adr/0096).
#include "kk/shop/telling.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/claim.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/lattice.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

// A box, a clerk who works with it, a kit of both.
const shop::Catalogue& toys() {
  static const shop::Catalogue c = [] {
    test::TempDir dir;
    test::write(dir / "words.ksl", "@words toys\ntype thing \"t\"\ntype parcel is=thing \"p\"\ntype ticket \"t\"\ncond expired \"e\"\n");
    test::write(dir / "box/node.ksl",
                "@node box\nru коробка\ngroup things\nversion 2\nG1 посылка находится\nchecked python code=0 all=0.9 G1=0.9\n\n"
                "@block box\npurpose keeps parcels\nkind leaf\nfn put(p) -> void\nfn take() -> parcel\n"
                "inv what was put is found\ninv what is late goes\n"
                "give box.G1 keeps(parcel) ev=put\ngive box.G2 drops(parcel) @expired ev=take\n"
                "proof box.G1 \"it is found\"\nproof box.G1 \"twice\"\nproof box.G2 \"it goes\"\n");
    test::write(dir / "box/python/box.py", "x = 1\n");
    test::write(dir / "box/cpp/api/box.hpp", "int x;\n");
    test::write(dir / "clerk/node.ksl",
                "@node clerk\nru приёмщик\ngroup people\ntake box\n\n@block clerk\npurpose looks at tickets\nkind leaf\nfn look(ticket) -> bool\n"
                "inv only a real ticket is good\ngive clerk.G1 verifies(ticket) ev=look\nproof clerk.G1 \"a false one is not\"\n");
    test::write(dir / "clerk/python/clerk.py", "x = 1\n");
    test::write(dir / "hall/node.ksl", "@node hall\nru зал\ngroup kit\npurpose all of it\ntake clerk\n");
    shop::Catalogue out;
    shop::add_folder(out, dir.path());
    REQUIRE_MESSAGE(out.problems.empty(), base::join(out.problems, "\n"));
    const auto box = std::ranges::find(out.nodes, "box", &shop::Node::id);
    box->checked[0].code = box->hash("python");
    return out;
  }();
  return c;
}

std::vector<project::Claim> claims(const std::vector<std::string>& texts) {
  std::vector<project::Claim> out;
  for (const auto& t : texts) out.push_back(*project::parse_claim(t));
  return out;
}

}  // namespace

TEST_CASE("telling: the nodes by group, the kits last") {
  CHECK(shop::list_text(toys()) ==
        "people\n"
        "  clerk  looks at tickets  (Python)\n"
        "things\n"
        "  box    keeps parcels  (C/C++, Python)\n"
        "kit\n"
        "  hall   all of it: clerk\n");
  CHECK(base::contains(shop::list_text(toys(), true), "  box    коробка  (C/C++, Python)\n"));
  CHECK(shop::list_text({toys().find("box")}) == "  box  keeps parcels  (C/C++, Python)\n");
}

TEST_CASE("telling: one node") {
  CHECK(shop::node_text(toys(), *toys().find("box")) ==
        "box, version 2: keeps parcels\n"
        "functions: put(p) -> void; take() -> parcel\n"
        "guarantees:\n"
        "  G1  what was put is found\n"
        "      keeps(parcel), 2 cases\n"
        "  G2  what is late goes\n"
        "      drops(parcel) @expired, 1 case\n"
        "code: C/C++ (not measured), Python (its tests notice 90% of small wrong changes)\n"
        "take it: karkas shop take box, or a new card with the line `origin shop:box`\n");
  const auto clerk = shop::node_text(toys(), *toys().find("clerk"));
  CHECK(base::contains(clerk, "works with: box (comes too)\n"));
  // The Russian text where there is one.
  const auto box = shop::node_text(toys(), *toys().find("box"), true);
  CHECK(base::contains(box, "box, version 2: коробка\n"));
  CHECK(base::contains(box, "  G1  посылка находится\n"));
  CHECK(base::contains(box, "  G2  what is late goes\n"));
  CHECK(shop::node_text(toys(), *toys().find("hall")) ==
        "hall, a kit: all of it\n"
        "brings: box, clerk\n"
        "take it: karkas shop take hall\n");
}

TEST_CASE("telling: a kit shows its example too (ADR 0127)") {
  auto c = toys();
  auto& hall = *std::ranges::find(c.nodes, "hall", &shop::Node::id);
  hall.files["about.md"] = "# hall\n";
  hall.files["python/example/main.py"] = "import box\nimport clerk\n";
  CHECK(shop::node_text(c, hall) ==
        "hall, a kit: all of it\n"
        "brings: box, clerk\n"
        "its blocks at work together: karkas shop about hall --lang python\n"
        "take it: karkas shop take hall\n");
  const test::TempDir project;
  const auto about = [&](const std::string& language) { return shop::answer(project.path(), c, {.about = "hall", .how = {.language = language}}, "mcp"); };
  REQUIRE(about(""));
  CHECK(*about("") == "# hall\n\nan example: karkas shop about hall --lang python\n");
  REQUIRE(about("python"));
  CHECK(base::contains(*about("python"), "```python\nimport box\nimport clerk\n```"));
}

TEST_CASE("telling: the author of a node, its modes, its rights and what it leaves to others (ADR 0104)") {
  test::TempDir dir;
  test::write(dir / "words.ksl", "@words toys\ntype light \"l\"\n");
  test::write(dir / "lamp/node.ksl",
              "@node lamp\nby ivan\nru лампа\ngroup things\nmode dim a little light\nmode bright all of it\nmode_ru dim немного света\nright files it remembers how bright it was\n"
              "not turns itself off\nnot_ru сама не гаснет\nnot has no colours\n\n@block lamp\npurpose gives light\nkind leaf\nfn on(mode)\ninv there is light\n"
              "give lamp.G1 keeps(light) ev=on\nproof lamp.G1 \"light\"\n");
  test::write(dir / "lamp/python/lamp.py", "x = 1\n");
  test::write(dir / "lamp/python/example/main.py", "import lamp\n");
  test::write(dir / "lamp/about.md", "# lamp\n\nTurn it on.\n");
  test::write(dir / "lamp/about.ru.md", "# lamp\n\nВключите.\n");
  shop::Catalogue c;
  shop::add_folder(c, dir.path());
  REQUIRE_MESSAGE(c.problems.empty(), base::join(c.problems, "\n"));
  const auto text = shop::node_text(c, *c.find("lamp"));
  CHECK_MESSAGE(text ==
                    "lamp, version 1, by ivan: gives light\n"
                    "functions: on(mode)\n"
                    "modes:\n"
                    "  dim     a little light\n"
                    "  bright  all of it\n"
                    "guarantees:\n"
                    "  G1  there is light\n"
                    "      keeps(light), 1 case\n"
                    "limits: turns itself off; has no colours\n"
                    "beside computing: files, it remembers how bright it was\n"
                    "code: Python (not measured)\n"
                    "how to use it: karkas shop about lamp\n"
                    "take it: karkas shop take lamp, or a new card with the line `origin shop:lamp`\n",
                text);
  CHECK(base::contains(shop::node_text(c, *c.find("lamp"), true), "  dim     немного света\n  bright  all of it\n"));
  CHECK(base::contains(shop::node_text(c, *c.find("lamp"), true), "limits: сама не гаснет; has no colours\n"));

  const auto about = [&](const shop::Ask& ask) {
    const auto r = shop::answer(dir.path(), c, ask, "test");
    return r ? *r : r.error().message;
  };
  CHECK(about({.about = "lamp"}) == "# lamp\n\nTurn it on.\n\nan example: karkas shop about lamp --lang python\n");
  CHECK(base::contains(about({.about = "lamp", .russian = true}), "Включите."));
  CHECK(about({.about = "lamp", .how = {.language = "python"}}) == "# lamp\n\nTurn it on.\n\nmain.py, Python:\n\n```python\nimport lamp\n```\n");
  CHECK(base::contains(about({.about = "lamp", .how = {.language = "cpp"}}), "lamp has no example in cpp"));
  CHECK(base::contains(about({.about = "lamb"}), "there is no node 'lamb'"));
  const auto none = shop::answer(dir.path(), toys(), {.about = "box"}, "test");
  REQUIRE(none);
  CHECK(*none == "box has no description yet: karkas shop show box\n");
}

TEST_CASE("telling: a choice") {
  const auto one = shop::pick(toys(), claims({"verifies(ticket)", "keeps(thing)"}));
  CHECK(shop::to_text(one) ==
        "clerk: 2 blocks (box, clerk)\n"
        "  verifies(ticket): clerk.G1\n"
        "  keeps(thing): box.G1 keeps(parcel), one kind of it\n"
        "  also: box.G2\n");
  const auto none = shop::pick(toys(), claims({"drops(ticket)", "keeps(parcel)"}));
  const auto text = shop::to_text(none);
  CHECK(base::contains(text, "box: 1 block\n  keeps(parcel): box.G1\n"));
  CHECK(base::contains(text, "no node gives drops(ticket)\n"));
  auto cut = one;
  cut.cut = true;
  CHECK(base::contains(shop::to_text(cut), "there are more choices"));
  CHECK(shop::to_text(shop::Choice{}) == "nothing was asked for\n");
}

TEST_CASE("telling: what nodes have in common") {
  const auto shop = shop::open_shop({}, {});
  const auto text = shop::to_text(shop::common(shop, {"cache", "sessions"}));
  CHECK(text.starts_with("cache, sessions\n  "));
  CHECK(base::contains(text, "cache.G"));
  CHECK(base::contains(text, "sessions.G"));
  CHECK(shop::to_text(shop::Family{{"box", "hall"}, {}}) == "box, hall: nothing in common\n");
}

TEST_CASE("telling: the ways a node is written (ADR 0103)") {
  const auto shop = shop::open_shop({}, {});
  const auto& passwords = *shop.find("passwords");
  CHECK(shop::variant_text(passwords, "python") == "Python");
  CHECK(shop::variant_text(passwords, "python.argon2") == "Python on Argon2id");
  CHECK(base::contains(shop::list_text({&passwords}), "(JavaScript, Python; on Argon2id too)\n"));
  const auto text = shop::node_text(shop, passwords);
  CHECK(base::contains(text, "Python on Argon2id (its tests notice "));
  CHECK(base::contains(text, "% of small wrong changes, needs argon2-cffi 25.1.0 (MIT))"));
  CHECK(base::contains(text, "\non Argon2id: " + passwords.stands_on("argon2")->text + " (base=argon2)\n"));
  CHECK(base::contains(shop::node_text(shop, passwords, true), "\non Argon2id: " + passwords.stands_on("argon2")->ru + " (base=argon2)\n"));
  const auto offer = shop::offer_text({&passwords});
  CHECK(base::contains(offer, "`base=<name>`"));
  CHECK(base::contains(offer, ". `base=argon2`: " + passwords.stands_on("argon2")->text + "\n"));
  CHECK_FALSE(base::contains(shop::offer_text({shop.find("undo")}), "base="));
}

TEST_CASE("telling: whatever is asked of the shop") {
  const test::TempDir project;
  auto ask = [&](const shop::Ask& a) {
    const auto r = shop::answer(project.path(), toys(), a, "mcp");
    return r ? *r : "refused: " + r.error().message;
  };
  CHECK(ask({}) == shop::list_text(toys()));
  CHECK(ask({.russian = true}) == shop::list_text(toys(), true));
  CHECK(ask({.wanted = {.words = "parcels"}}) == "  box  keeps parcels  (C/C++, Python)\n");
  CHECK(ask({.wanted = {.words = "weather"}}) == "nothing in the library is about 'weather': karkas shop list\n");
  CHECK(ask({.wanted = {.filter = {.group = "things"}}}) == "things\n  box  keeps parcels  (C/C++, Python)\n");
  CHECK(ask({.wanted = {.filter = {.group = "things", .language = "javascript"}}}) == "nothing in the library is of that kind (topic: things; language: JavaScript): karkas shop list\n");
  CHECK(ask({.node = "box"}) == shop::node_text(toys(), *toys().find("box")));
  CHECK(ask({.node = "parcels"}) == "refused: there is no node 'parcels' (box?)");
  CHECK(ask({.needs = {"verifies(ticket)", "box.G1"}}) == shop::to_text(shop::pick(toys(), claims({"verifies(ticket)", "keeps(parcel)"}))));
  CHECK(ask({.needs = {"keeps parcels"}}).starts_with("refused: "));
}

TEST_CASE("telling: the common types with their meaning, and how one becomes another (ADR 0114)") {
  const auto all = shop::open_shop({}, {});
  const auto types = shop::types_text(all);
  CHECK_MESSAGE(base::contains(types, "point_down: a point of a picture"), types);
  CHECK_MESSAGE(base::contains(types, "  given by camera_2d.update\n  taken by camera_2d.update.player\n  becomes point_up (coordinates.flip_y), point_share (coordinates.to_share)\n"), types);
  CHECK(base::contains(shop::types_text(all, true), "seconds: длина времени"));
  CHECK(base::contains(shop::node_text(all, *all.find("camera_2d")), "common types: update.player is point_down; update.dt is seconds; update gives point_down"));
  const auto loses = shop::to_text(all, *shop::way(all, "color", "color_text"));
  CHECK_MESSAGE(base::contains(loses, "color -> color_bytes: colors.to_bytes(color) -> bytes, LOSES what lies between"), loses);
  CHECK(base::contains(loses, "take it: karkas shop take colors\n"));
  CHECK(base::contains(shop::to_text(all, *shop::way(all, "camera_2d.update", "camera_2d.update.player")), "both speak it"));
}

TEST_CASE("telling: a few words that need the code on a base are answered with that base (ADR 0103)") {
  const test::TempDir project;
  const auto web = shop::open_shop({}, {});
  auto ask = [&](const std::string& words, bool russian = false) {
    const auto r = shop::answer(project.path(), web, {.wanted = {.words = words}, .russian = russian}, "mcp");
    return r ? *r : "refused: " + r.error().message;
  };
  const auto cache = ask("a cache that survives a restart");
  CHECK_MESSAGE(cache.starts_with("  cache  keeps what was computed for a while: a limit of entries, a time to live  (C/C++, JavaScript, Python; on SQLite too)\n"
                                  "         only on SQLite: in a file: what was put survives a restart, several processes share it\n"), cache);
  CHECK(base::contains(ask("кэш, который переживает перезапуск", true), "\n         only on SQLite: в файле: записи переживают перезапуск, они общие для нескольких процессов\n"));
  // Of what comes along: whose code it is.
  const auto login = ask("login, nobody is signed out by a restart");
  CHECK_MESSAGE(base::contains(login, "only sessions on SQLite: nobody is signed out by a restart, "), login);
  CHECK_FALSE(base::contains(ask("keeps values for a minute"), "only on"));
}

TEST_CASE("telling: a described block is answered line by line (ADR 0103)") {
  const test::TempDir project;
  auto ask = [&](const shop::Wanted& w) {
    const auto r = shop::answer(project.path(), toys(), {.wanted = w}, "mcp");
    return r ? *r : "refused: " + r.error().message;
  };
  CHECK(ask({.functions = {"put(parcel)", "take(now)", "fly()"}, .gives = {"what was put is found"}}) ==
        "  box    keeps parcels  (C/C++, Python)\n"
        "         has put(parcel): put(p) -> void\n"
        "         near take(now): take() -> parcel\n"
        "         lacks fly()\n"
        "         has what was put is found: box.G1\n"
        "  clerk  looks at tickets  (Python)\n"  // the box comes along with it
        "         has put(parcel): put(p) -> void of box\n"
        "         near take(now): take() -> parcel of box\n"
        "         lacks fly()\n"
        "         has what was put is found: box.G1\n"
        "  hall   all of it: clerk\n"
        "         has put(parcel): put(p) -> void of box\n"
        "         near take(now): take() -> parcel of box\n"
        "         lacks fly()\n"
        "         has what was put is found: box.G1\n");
  // One that has all of it with what comes along is told first, nothing has to be put together.
  const auto both = ask({.gives = {"what is late goes", "only a real ticket is good"}});
  CHECK_MESSAGE(both.starts_with("  clerk  looks at tickets  (Python)\n         has what is late goes: box.G2\n"), both);
  CHECK_FALSE(base::contains(both, "together: "));
  CHECK_FALSE(base::contains(ask({.gives = {"what is late goes", "what was put is found"}}), "together: "));  // the box has both
  const auto web = shop::open_shop({}, {});
  const auto all = shop::answer(project.path(), web, {.wanted = {.gives = {"cache.G3", "undo.G1", "retry.G1"}}}, "mcp");
  REQUIRE(all);
  CHECK_MESSAGE(base::contains(*all, "together: cache + retry + undo (3 blocks: "), *all);
  // Code on a base has it: which base, and what it gives there.
  const auto kept = shop::answer(project.path(), web, {.wanted = {.functions = {"take()"}, .gives = {"survives a restart"}}}, "mcp");
  REQUIRE(kept);
  CHECK_MESSAGE(base::contains(*kept, "has survives a restart: on SQLite: jobs survive a restart, several processes work on one queue\n"), *kept);
  CHECK_MESSAGE(base::contains(*kept, "has survives a restart: job_queue on SQLite: jobs survive"), *kept);  // of the kit that brings it
  const auto russian = shop::answer(project.path(), web, {.wanted = {.gives = {"переживает перезапуск"}}, .russian = true}, "mcp");
  REQUIRE(russian);
  CHECK_MESSAGE(base::contains(*russian, "on SQLite: задачи переживают перезапуск"), *russian);
  // Many hits: the best are told line by line, the others counted.
  const auto many = shop::answer(project.path(), web, {.wanted = {.functions = {"take()"}}}, "mcp");
  REQUIRE(many);
  CHECK(base::split(*many, '\n').size() < 20);
}

TEST_CASE("telling: taking nodes is a change that waits") {
  const test::TempDir project;
  test::write(project / "project.ksl", "@project post\nlang    python\n");
  test::write(project / "blocks/app/block.ksl", "@block app\npurpose starts the program\nkind    entry\nthread  main\n");
  const auto c = shop::open_shop({}, {});
  shop::Ask ask{.take = {"login"}};
  ask.how.users = {"app"};
  const auto r = shop::answer(project.path(), c, ask, "mcp");
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  CHECK(r->starts_with("proposed C-0001: passwords, sessions, rate_limiter, login\n"));
  CHECK(base::contains(*r, "karkas approve C-0001"));
  const auto change = test::read(project / ".karkas/changes/C-0001.ksl");
  CHECK(base::contains(change, "takes login from the library\n"));
  CHECK(base::contains(change, "+ @block passwords"));
  CHECK_FALSE(std::filesystem::exists(project / "blocks/login"));
  // The project has imported code: a person says --anyway, and the change goes through as it is.
  test::write(project / "blocks/old/block.ksl", "@block old\npurpose is old\nkind    leaf\nthread  main\nfiles   old.py\ninv     is old\n");
  test::write(project / "old.py", "x = 1\n");
  CHECK(base::contains(shop::answer(project.path(), c, {.take = {"cache"}}, "mcp").error().message, "--anyway"));
  shop::Ask anyway{.take = {"cache"}};
  anyway.how.anyway = true;
  const auto taken = shop::answer(project.path(), c, anyway, "shop");
  REQUIRE_MESSAGE(taken, (taken ? "" : taken.error().str()));
  CHECK(taken->starts_with("proposed C-0002: cache\n"));
}

TEST_CASE("telling: what the architect may take") {
  CHECK(shop::offer_text({}) == "");
  const auto text = shop::offer_text({toys().find("box"), toys().find("clerk")});
  CHECK(base::contains(text, "`origin shop:<node>`"));
  CHECK(base::contains(text, "\n- box: keeps parcels. put, take\n"));
  CHECK(base::contains(text, "\n- clerk: looks at tickets. look. Works with: box\n"));
  CHECK_FALSE(base::contains(text, "lang="));
  CHECK(base::contains(shop::offer_text({toys().find("box")}, true), "lang=python"));
  // The whole list has a place in a prompt.
  std::vector<const shop::Node*> all;
  const auto shop = shop::open_shop({}, {});
  for (const auto& n : shop.nodes) {
    if (n.block) all.push_back(&n);
  }
  CHECK(shop::offer_text(all).size() < 6000);
}

TEST_CASE("telling: code whose library asks something of the program comes only by its name, and says it (ADR 0125)") {
  const test::TempDir dir;
  test::write(dir / "words.ksl", "@words toys\ntype sheet \"a page\"\n");
  const auto node = [&](const std::string& id, const std::string& licence, const std::string& give) {
    test::write(dir / (id + "/node.ksl"), "@node " + id + "\nru читает страницы\ngroup things\ninstall python lib_of_" + id + " 1.2 " + licence + "\n\n@block " + id +
                                              "\npurpose reads printed pages\nkind leaf\nfn read() -> sheet\ninv a page is kept\ngive " + id + ".G1 " + give + " ev=read\nproof " + id + ".G1 \"it is\"\n");
    test::write(dir / (id + "/python/" + id + ".py"), "x = 1\n");
  };
  node("free_pages", "MIT", "keeps(sheet)");
  node("strict_pages", "GPL-3.0-only", "keeps(sheet)");
  shop::Catalogue c;
  shop::add_folder(c, dir.path());
  REQUIRE_MESSAGE(c.problems.empty(), base::join(c.problems, "\n"));
  const auto said = [&](const shop::Ask& ask) {
    const auto r = shop::answer(dir.path(), c, ask, "test");
    REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
    return *r;
  };
  shop::Ask words, named, needs, show;
  words.wanted.words = "printed pages";
  named.wanted.words = "strict_pages";
  needs.needs = {"keeps(sheet)"};
  show.node = "strict_pages";
  CHECK_MESSAGE(base::contains(said(words), "free_pages"), said(words));
  CHECK_FALSE_MESSAGE(base::contains(said(words), "strict_pages"), said(words));
  CHECK_MESSAGE(base::contains(said(needs), "free_pages"), said(needs));
  CHECK_FALSE_MESSAGE(base::contains(said(needs), "strict_pages"), said(needs));
  CHECK_MESSAGE(base::contains(said(named), "strict_pages"), said(named));
  CHECK_MESSAGE(base::contains(said(show), "licence GPL-3.0-only of lib_of_strict_pages: your program has to be given away under it too\n"), said(show));
  CHECK(base::contains(said({}), "strict_pages"));  // the list is all there is
  // Taken by its name it comes, and whoever takes it is told.
  test::write(dir / "project.ksl", "@project reader\nlang python\n");
  shop::Ask take;
  take.take = {"strict_pages"};
  CHECK_MESSAGE(base::contains(said(take), "note: strict_pages needs lib_of_strict_pages 1.2 (GPL-3.0-only)\nnote: licence GPL-3.0-only of lib_of_strict_pages: your program"), said(take));
}
