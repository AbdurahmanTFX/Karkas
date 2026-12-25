// The library in the internet (docs/adr/0105): a folder is published and brought to another computer. No network: the address is read from
// the folder itself.
#include "library_fixture.hpp"

using namespace kk;
using namespace kk::test_library;

TEST_CASE("online: a published block comes to another computer whole and works there without the internet") {
  Library l;
  l.block("steps", 1);
  const auto p = l.publish({"steps"});
  REQUIRE_MESSAGE(p, p.error().message);
  CHECK(p->serial == 1);
  CHECK(p->blocks == std::vector<std::string>{"karkas/steps 1"});

  const auto u = l.update();
  REQUIRE_MESSAGE(u, u.error().message);
  CHECK(u->serial == 1);
  CHECK(u->date == "2026-12-25");
  CHECK(u->added == std::vector<std::string>{"steps 1"});
  CHECK(u->problems.empty());

  l.no_network = true;
  const auto c = l.brought();
  CHECK(list(c.problems) == "");
  const auto* n = c.find("steps");
  REQUIRE(n != nullptr);
  const auto original = l.read();
  CHECK(n->files == original.find("steps")->files);
  CHECK(n->card == original.find("steps")->card);
  CHECK(shop::check_node(c, *n).empty());  // its words came along
}

TEST_CASE("online: what is there already is not read a second time, a newer version takes its place") {
  Library l;
  l.block("steps", 1);
  l.block("other", 1);
  l.published({"steps", "other"});
  REQUIRE(l.update());
  const auto again = l.update();
  REQUIRE(again);
  CHECK(l.asked == std::vector<std::string>{"catalogue.json"});
  CHECK(again->added.empty());
  CHECK(again->renewed.empty());

  l.block("steps", 2, "def next(): return 2\n");
  l.published({"steps"});
  const auto u = l.update();
  REQUIRE(u);
  CHECK(l.asked.size() == 2);
  CHECK(u->serial == 2);
  CHECK(u->renewed == std::vector<std::string>{"steps 2"});
  CHECK(l.brought().find("steps")->version == 2);
  CHECK(base::contains(l.brought().find("steps")->files.at("python/steps.py"), "return 2"));
  CHECK(l.brought().find("other") != nullptr);
}

TEST_CASE("online: a catalogue nobody signed, another one signed, or a changed one brings nothing") {
  Library l;
  l.block("steps", 1);
  l.published({"steps"});
  const auto nothing = [&](const Result<shop::Updated>& u) {
    REQUIRE_FALSE(u);
    CHECK(base::contains(u.error().message, "signed"));
    CHECK(l.brought().nodes.empty());
    CHECK(l.asked.size() <= 1);  // no file of a block was read for it
  };
  const auto other = base::public_key(base::new_secret()).value();
  nothing(l.update({other}));
  nothing(l.update({}));
  const auto good = test::read(l.site / "catalogue.json");
  l.instead["catalogue.json"] = base::replace_all(good, "karkas/steps", "karkas/stepz");
  nothing(l.update());
  l.instead["catalogue.json"] = "<html>not here</html>";
  nothing(l.update());
  l.instead.clear();
  CHECK(l.update({other, kKey}));  // one of the keys is enough
}

TEST_CASE("online: a block that is not the signed one, byte for byte, does not come, and the one that was there stays") {
  Library l;
  l.block("steps", 1);
  l.published({"steps"});
  REQUIRE(l.update());
  l.block("steps", 2, "def next(): return 2\n");
  l.block("other", 1);
  l.published({"steps", "other"});
  const auto entry = [&] {
    for (const auto& e : fs::recursive_directory_iterator(l.site.path())) {
      if (const auto n = fs::relative(e.path(), l.site.path()).generic_string(); base::contains(n, "steps") && base::contains(n, "2")) return n;
    }
    return std::string();
  }();
  l.instead[entry] = packed_anew(test::read(l.site / entry), [](Files& f) { f["python/steps.py"] = "def next(): return 3\n"; });
  const auto u = l.update();
  REQUIRE(u);
  CHECK(u->added == std::vector<std::string>{"other 1"});  // the others are not held up by it
  CHECK(base::contains(list(u->problems), "steps"));
  CHECK(l.brought().find("steps")->version == 1);

  l.instead.clear();
  const auto later = l.update();  // asked for again although the catalogue is the same
  REQUIRE(later);
  CHECK(later->renewed == std::vector<std::string>{"steps 2"});
}

TEST_CASE("online: an older catalogue than the last one is refused") {
  Library l;
  l.block("steps", 1);
  l.published({"steps"});
  const auto first = test::read(l.site / "catalogue.json");
  REQUIRE(l.update());
  l.published({}, {{"steps", 1, "it loses a number"}});
  REQUIRE(l.update());
  CHECK(l.brought().find("steps") == nullptr);
  l.instead["catalogue.json"] = first;  // signed, but from before the block was withdrawn
  const auto u = l.update();
  REQUIRE_FALSE(u);
  CHECK(base::contains(u.error().message, "older"));
  CHECK(l.brought().find("steps") == nullptr);
}

TEST_CASE("online: without the internet everything stays as it was, and it is said") {
  Library l;
  l.block("steps", 1);
  l.published({"steps"});
  REQUIRE(l.update());
  l.no_network = true;
  const auto u = l.update();
  REQUIRE_FALSE(u);
  CHECK(base::contains(u.error().message, "no route to host"));
  CHECK(l.brought().find("steps") != nullptr);
}

TEST_CASE("online: a withdrawn version goes, the one before it comes back") {
  Library l;
  l.block("steps", 1);
  l.published({"steps"});
  l.block("steps", 2, "def next(): return 2\n");
  l.published({"steps"});
  REQUIRE(l.update());
  REQUIRE(l.brought().find("steps")->version == 2);
  l.published({}, {{"steps", 2, "it loses a number"}});
  const auto u = l.update();
  REQUIRE(u);
  CHECK(l.brought().find("steps")->version == 1);
  CHECK(l.brought().withdrawn == std::vector<shop::Withdrawn>{{"steps", 2, "it loses a number"}});

  l.published({}, {{"steps", 1, "that one too"}});
  const auto all = l.update();
  REQUIRE(all);
  CHECK(all->removed == std::vector<std::string>{"steps 1"});
  CHECK(l.brought().nodes.empty());
}

TEST_CASE("online: a file of a block never gets out of its folder, whoever signed it") {
  for (const std::string bad : {"../../evil.py", "/etc/evil", "python/../../evil.py", "C:/evil", "python\\..\\evil", "", "python//x.py", ".git/config", "python/"}) {
    CAPTURE(bad);
    Library l;
    l.block("steps", 1);
    l.published({"steps"});
    const auto file = l.file_of("steps");
    const auto text = packed_anew(test::read(l.site / file), [&](Files& f) { f[bad] = "evil"; });
    test::write(l.site / file, text);
    l.sign_anew([&](json& c) {
      c["blocks"][0]["sha256"] = base::sha256_hex(text);
      c["blocks"][0]["size"] = text.size();
    });
    const auto u = l.update();
    REQUIRE(u);
    CHECK(u->added.empty());
    CHECK(base::contains(list(u->problems), "steps"));
    CHECK(l.brought().nodes.empty());
    for (const auto& e : fs::recursive_directory_iterator(l.box.path())) CHECK((e.is_directory() || e.path().filename() == "library.json" || e.path().filename() == "words.ksl"));
  }
}

TEST_CASE("online: a block is the one the catalogue says: its name, its version, its author") {
  const auto with = [](const std::string& key, const json& value) {
    Library l;
    l.block("steps", 1);
    l.published({"steps"});
    l.sign_anew([&](json& c) { c["blocks"][0][key] = value; });
    const auto u = l.update();
    REQUIRE(u);
    CHECK(u->added.empty());
    CHECK_FALSE(u->problems.empty());
    CHECK(l.brought().nodes.empty());
  };
  with("id", "stepz");
  with("version", 7);
  with("name", "ivan/steps");
  with("id", "../steps");
  with("file", "../catalogue.json");
}

TEST_CASE("online: a catalogue of a later Karkas, and an address without encryption, are refused with words") {
  Library l;
  l.block("steps", 1);
  l.published({"steps"});
  const auto plain = l.update({kKey}, "http://library.example");
  REQUIRE_FALSE(plain);
  CHECK(base::contains(plain.error().message, "https"));
  CHECK(l.asked.empty());
  l.sign_anew([](json& c) { c["format"] = 3; });
  const auto u = l.update();
  REQUIRE_FALSE(u);
  CHECK(base::contains(u.error().message, "newer Karkas"));
}

TEST_CASE("online: a block this Karkas cannot read yet does not hold up the others") {
  Library l;
  l.block("steps", 1);
  l.block("other", 1);
  l.published({"steps", "other"});
  const auto file = l.file_of("steps");
  const auto text = packed_anew(test::read(l.site / file), [](Files& f) { f["node.ksl"] = base::replace_all(f["node.ksl"], "group   ours", "tomorrow ours"); });
  test::write(l.site / file, text);
  l.sign_anew([&](json& c) {
    for (auto& b : c["blocks"]) {
      if (b["id"] != "steps") continue;
      b["sha256"] = base::sha256_hex(text);
      b["size"] = text.size();
    }
  });
  const auto u = l.update();
  REQUIRE(u);
  CHECK(u->added == std::vector<std::string>{"other 1"});
  CHECK(base::contains(list(u->problems), "steps"));
}

TEST_CASE("online: only whole blocks are published") {
  const Library l;
  l.block("steps", 1);
  fs::remove(l.ours / "steps/about.md");
  const auto p = l.publish({"steps"});
  REQUIRE_FALSE(p);
  CHECK(base::contains(p.error().message, "about.md"));
  CHECK_FALSE(fs::exists(l.site / "catalogue.json"));
  CHECK_FALSE(l.publish({"nobody"}));
}

TEST_CASE("online: a published version is never changed, a lower one and a withdrawn one do not come back") {
  const Library l;
  l.block("steps", 2);
  l.published({"steps"});
  const auto same = l.publish({"steps"});
  REQUIRE(same);
  CHECK_FALSE(same->changed);
  CHECK(same->serial == 1);
  const auto before = test::read(l.site / "catalogue.json");

  const auto refused = [&](const std::string& says) {
    const auto p = l.publish({"steps"});
    REQUIRE_FALSE(p);
    CHECK_MESSAGE(base::contains(p.error().message, says), p.error().message);
    CHECK(test::read(l.site / "catalogue.json") == before);
  };
  l.block("steps", 2, "def next(): return 9\n");
  refused("version");
  l.block("steps", 1);
  refused("version");
  l.block("steps", 3, "def next(): ...\n", "ivan");
  refused("karkas/steps");  // the name is taken
}

TEST_CASE("online: a withdrawn version is not published again, and only what is there can be withdrawn") {
  const Library l;
  l.block("steps", 1);
  l.published({"steps"});
  l.published({}, {{"steps", 1, "it loses a number"}});
  CHECK_FALSE(l.publish({"steps"}));
  CHECK_FALSE(l.publish({}, {{"steps", 5, "no such version"}}));
  CHECK_FALSE(l.publish({}, {{"steps", 1, ""}}));  // people are told why
}

TEST_CASE("online: a block that takes another one is published with it or after it") {
  const Library l;
  l.block("steps", 1);
  l.block("other", 1, "def next(): ...\n", "karkas", "take    steps\n");
  const auto alone = l.publish({"other"});
  REQUIRE_FALSE(alone);
  CHECK(base::contains(alone.error().message, "steps"));
  CHECK(l.publish({"other", "steps"}));
}

TEST_CASE("online: the site is only continued with the key it was begun with") {
  const Library l;
  l.block("steps", 1);
  l.published({"steps"});
  l.block("other", 1);
  const auto p = l.publish({"other"}, {}, base::new_secret());
  REQUIRE_FALSE(p);
  CHECK(base::contains(p.error().message, "key"));
}

TEST_CASE("online: a project hears of newer and of withdrawn versions of the blocks it took") {
  test::TempDir p("project");
  test::write(p / "project.ksl", "@project demo\nlang    python\n");
  test::write(p / "blocks/a/block.ksl", "@block a\npurpose counts\nkind    leaf\norigin  shop:steps@1\n");
  test::write(p / "blocks/b/block.ksl", "@block b\npurpose counts\nkind    leaf\norigin  shop:other@1\n");
  test::write(p / "blocks/c/block.ksl", "@block c\npurpose ours\nkind    leaf\n");
  const auto s = project::load_schema(p.path());
  REQUIRE(s);
  Library l;
  l.block("steps", 2);
  l.block("other", 1);
  l.published({"steps", "other"});
  l.published({}, {{"other", 1, "it loses a number"}});
  REQUIRE(l.update());
  const auto said = shop::news(s->blocks, l.brought());
  REQUIRE(said.size() == 2);
  CHECK(said[0] == shop::News{.block = "a", .node = "steps", .version = 1, .newer = 2, .withdrawn = ""});
  CHECK(said[1] == shop::News{.block = "b", .node = "other", .version = 1, .newer = 0, .withdrawn = "it loses a number"});
  CHECK(shop::to_text(said[0]) == "a: the library has version 2 of steps, this is version 1: karkas shop renew a");
  CHECK(shop::to_text(said[1]) == "b: version 1 of other was withdrawn: it loses a number");
}

TEST_CASE("online: what an update brought is told in a few lines") {
  shop::Updated u{.serial = 4, .date = "2026-12-25"};
  CHECK(shop::to_text(u) == "the library of 2026-12-25: nothing new\n");
  u.added = {"a 1", "b 2"};
  u.renewed = {"c 3"};
  u.removed = {"d 1"};
  u.problems = {"e: no"};
  CHECK(shop::to_text(u) == "the library of 2026-12-25\n  new: a 1, b 2\n  newer version: c 3\n  gone: d 1\n  not brought: e: no\n");
}

TEST_CASE("online: a program that started an update reads what came of it") {
  const shop::Updated u{.serial = 4, .date = "2026-12-25", .added = {"a 1", "b 2"}, .renewed = {"c 3"}, .removed = {"d 1"}, .problems = {"e: \"no\""}};
  const auto json = shop::to_json(u);
  CHECK(json.find('\n') == std::string::npos);
  CHECK(json.starts_with("{"));
  CHECK(shop::updated_from(json) == u);
  CHECK(shop::updated_from("no json") == shop::Updated{});
}

TEST_CASE("online: the program knows the key of the library, and it is a public one") {
  REQUIRE_FALSE(shop::library_keys().empty());
  // Signed once with the secret half, which lies in no repository.
  const std::string signature = "acbc53f9c476ab0397ae806b62b38a14ad57b4b22b65fa9f5a2f3b73d548669a50207ba61d840995f2a716a6d3c41e49c604be9f8f4e4019cb3a3855aa0aec0e";
  CHECK(std::ranges::any_of(shop::library_keys(), [&](const auto& k) { return base::signed_by(k, "the library of Karkas", signature); }));
}

TEST_CASE("online: the catalogue says of a block what its card on the page shows") {
  Library l;
  l.block("steps", 1);
  l.published({"steps"});
  const auto whole = json::parse(test::read(l.site / "catalogue.json"));
  const auto inner = json::parse(whole["catalogue"].get<std::string>());
  const auto b = inner["blocks"][0];
  CHECK(b["file"] == "blocks/karkas/steps/1.zip");
  CHECK(b["functions"] == json{"next() -> int", "set_mode(mode)"});
  CHECK(b["guarantees"] == 3);
  CHECK(b["noticed"] == 0.95);  // the least of its variants
  CHECK(b["date"] == "2026-12-25");
  CHECK(b["takes"] == json::array());
}

TEST_CASE("online: a library that is begun anew goes on behind the last catalogue people have") {
  Library l;
  l.block("steps", 1);
  l.published({"steps"});
  l.published({}, {{"steps", 1, "begun anew"}});
  REQUIRE(l.update());  // catalogue 2
  fs::remove_all(l.site / "blocks");
  fs::remove(l.site / "catalogue.json");
  const auto p = shop::publish(l.read(), {.site = l.site.path(), .nodes = {"steps"}, .withdraw = {}, .secret = kSecret, .date = "2026-12-26", .after = 2});
  REQUIRE(p);
  CHECK(p->serial == 3);
  const auto u = l.update();
  REQUIRE_MESSAGE(u, u.error().message);
  CHECK(u->added == std::vector<std::string>{"steps 1"});
}
