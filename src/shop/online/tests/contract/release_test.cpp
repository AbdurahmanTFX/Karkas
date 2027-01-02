// The blocks of other people (docs/adr/0107): handed in as one file, approved on the page, signed by the moderator on the own computer.
#include "library_fixture.hpp"

using namespace kk;
using namespace kk::test_library;

namespace {

// The library with karkas/steps 1, and ann with a block of hers.
struct Moderated : Library {
  Library ann;
  json approved = json::array();
  std::vector<std::pair<std::string, std::string>> sent;  // address, body
  std::vector<std::string> shown;                         // blocks the moderator was asked about
  bool yes = true;
  std::string refusal;                                    // of the server
  std::vector<std::string> beside;                        // "steps 2 strides": tried because strides works with it
  std::string broken;
  static inline std::map<std::string, std::string> handed;  // by sum

  Moderated() {
    block("steps", 1);
    published({"steps"});
    REQUIRE(update());
  }
  std::string hands_in(const std::string& id, int version = 1, const std::string& by = "ann", const std::string& code = "def next(): ...\n") {
    ann.block(id, version, code, by);
    const auto c = ann.read();
    const auto text = shop::bundle(brought(), *c.find(id));
    REQUIRE_MESSAGE(text, text.error().message);
    approve(by + "/" + id, version, *text);
    return *text;
  }
  void approve(const std::string& name, int version, const std::string& text) {
    const auto sum = base::sha256_hex(text);
    handed[sum] = text;
    approved.push_back({{"name", name}, {"version", version}, {"sha256", sum}, {"size", text.size()}});
    instead["api/approved"] = approved.dump();
    instead["api/approved/" + sum] = text;
  }
  Result<shop::Released> release(std::vector<std::string> nodes = {}, const std::string& secret = kSecret, std::vector<shop::Withdrawn> withdraw = {}) {
    if (!instead.contains("api/approved")) instead["api/approved"] = "[]";
    auto own = nodes.empty() ? shop::Catalogue{} : read();
    return shop::release(std::move(own), get(),
                         [this](const std::string& url, const std::string& body) -> Result<std::string> {
                           if (!refusal.empty()) return fail("http", refusal);
                           sent.emplace_back(url, body);
                           return std::string("{}");
                         },
                         {.address = kAddress, .secret = secret, .date = "2026-12-26", .store = store, .nodes = std::move(nodes), .withdraw = std::move(withdraw),
                          .agree = [this](const shop::Asked& a) {
                            shown.push_back(a.node.full_name() + (a.before == nullptr ? " new" : " after " + std::to_string(a.before->version)));
                            CHECK(test::read(a.code / "node.ksl") == a.node.card);
                            CHECK(handed.contains(a.sha256));
                            return yes;
                          },
                          .holds = [this](const shop::Catalogue& then, const shop::Node& n) -> VoidResult {
                            for (const auto* taker : shop::takers(then, n.id)) beside.push_back(n.id + " " + std::to_string(n.version) + " " + taker->id);
                            if (!broken.empty()) return fail("shop", broken);
                            return {};
                          }});
  }
  // What the server does with it: the signed catalogue and the new files.
  void laid() {
    // As the server reads them: base64.
    const auto bytes = [](const std::string& text) {
      for (const auto& [_, archive] : handed) {
        if (base::base64(archive) == text) return archive;
      }
      FAIL("a file nobody handed in");
      return std::string();
    };
    REQUIRE(sent.size() == 1);
    CHECK(sent[0].first == kAddress + "/api/release");
    const auto j = json::parse(sent[0].second);
    CHECK(base::signed_by(kKey, j["catalogue"].get<std::string>(), j["signature"].get<std::string>()));
    test::write(site / "catalogue.json", json{{"signature", j["signature"]}, {"catalogue", j["catalogue"]}}.dump());
    for (const auto& [file, text] : j["files"].items()) test::write(site / file, bytes(text.get<std::string>()));
  }
};

}  // namespace

TEST_CASE("release: a block a moderator approved is signed after a yes and comes to everybody") {
  Moderated m;
  const auto text = m.hands_in("hops");
  const auto r = m.release();
  REQUIRE_MESSAGE(r, r.error().message);
  CHECK(r->serial == 2);
  CHECK(r->blocks == std::vector<std::string>{"ann/hops 1"});
  CHECK(list(r->left) == "");
  CHECK(m.shown == std::vector<std::string>{"ann/hops new"});
  CHECK(json::parse(m.sent.at(0).second)["files"] == json{{"blocks/ann/hops/1.zip", base::base64(text)}});
  CHECK_FALSE(base::contains(m.sent[0].second, kSecret));
  m.laid();
  const auto u = m.update();
  REQUIRE_MESSAGE(u, u.error().message);
  CHECK(u->added == std::vector<std::string>{"hops 1"});
  CHECK(list(u->problems) == "");
  const auto c = m.brought();
  CHECK(c.find("hops")->full_name() == "ann/hops");
  CHECK(list(shop::lacking(c, *c.find("hops"))) == "");  // the words of the library are still there
}

TEST_CASE("release: without a yes nothing is signed and nothing is sent") {
  Moderated m;
  m.hands_in("hops");
  m.yes = false;
  const auto r = m.release();
  REQUIRE_MESSAGE(r, r.error().message);
  CHECK(r->blocks.empty());
  CHECK_MESSAGE(base::contains(list(r->left), "ann/hops 1: "), list(r->left));
  CHECK(m.sent.empty());
  Moderated none;
  const auto n = none.release();
  REQUIRE_MESSAGE(n, n.error().message);
  CHECK(n->blocks.empty());
  CHECK(none.sent.empty());
}

TEST_CASE("release: a newer version is shown beside the one the library has") {
  Moderated m;
  m.hands_in("hops");
  REQUIRE(m.release());
  m.laid();
  m.sent.clear(), m.shown.clear();
  m.approved = json::array();
  m.hands_in("hops", 2, "ann", "def next(): return 2\n");
  const auto r = m.release();
  REQUIRE_MESSAGE(r, r.error().message);
  CHECK(r->serial == 3);
  CHECK(m.shown == std::vector<std::string>{"ann/hops after 1"});
}

TEST_CASE("release: what is not the approved text, not by the rules or not the author's name stays behind, the others come") {
  Moderated m;
  const auto good = m.hands_in("hops");
  // The server gives another text than the one that was approved.
  const auto other = m.hands_in("jumps");
  m.instead["api/approved/" + base::sha256_hex(other)] = other + " ";
  // The list speaks of another block than the file.
  m.approve("bob/walks", 1, base::replace_all(good, "hops", "walks"));
  // A name of karkas under another author.
  m.hands_in("steps", 5);
  // A block that lacks its description, brought past the page.
  const auto bare = packed_anew(m.hands_in("turns"), [](Files& f) { f.erase("about.md"); });
  m.approved.erase(m.approved.size() - 1);
  m.approve("ann/turns", 1, bare);
  // One with a way out of its folder.
  m.approve("ann/hops", 1, packed_anew(good, [](Files& f) { f["../evil.py"] = "x"; }));
  const auto r = m.release();
  REQUIRE_MESSAGE(r, r.error().message);
  CHECK(r->blocks == std::vector<std::string>{"ann/hops 1"});
  CHECK_MESSAGE(r->left.size() == 5, list(r->left));
  for (const char* what : {"ann/jumps 1: ", "bob/walks 1: ", "ann/steps 5: ", "ann/turns 1: ", "ann/hops 1: "}) CHECK_MESSAGE(base::contains(list(r->left), what), list(r->left));
  CHECK(m.shown == std::vector<std::string>{"ann/hops new"});  // nobody is asked about the rest
}

TEST_CASE("release: the moderator's own blocks and a withdrawal go the same way") {
  Moderated m;
  m.block("strides", 1);
  const auto r = m.release({"strides"});
  REQUIRE_MESSAGE(r, r.error().message);
  CHECK(r->blocks == std::vector<std::string>{"karkas/strides 1"});
  const auto own = shop::bundle(m.brought(), *m.read().find("strides"));
  REQUIRE(own);
  Moderated::handed["own"] = *own;
  CHECK(m.shown.empty());
  m.laid();
  const auto u = m.update();
  REQUIRE_MESSAGE(u, u.error().message);
  CHECK(u->added == std::vector<std::string>{"strides 1"});

  m.sent.clear();
  const auto gone = m.release({}, kSecret, {{"strides", 1, "it falls"}});
  REQUIRE_MESSAGE(gone, gone.error().message);
  CHECK(gone->blocks.empty());
  CHECK(json::parse(m.sent.at(0).second)["files"] == json::object());
  m.laid();
  REQUIRE(m.update());
  CHECK(m.brought().find("strides") == nullptr);
  m.sent.clear();
  CHECK_FALSE(m.release({}, kSecret, {{"strides", 7, "there is none"}}));
  CHECK(m.sent.empty());
}

TEST_CASE("release: another key, an older catalogue and a server that says no are errors, nothing is signed for them") {
  Moderated m;
  m.hands_in("hops");
  const std::string another(64, '7');
  const auto wrong = m.release({}, another);
  REQUIRE_FALSE(wrong);
  CHECK(m.shown.empty());
  // The moderator's computer knows catalogue 2, the server shows 1 again.
  const auto old = test::read(m.site / "catalogue.json");
  REQUIRE(m.release());
  m.laid();
  REQUIRE(m.update());
  test::write(m.site / "catalogue.json", old);
  m.sent.clear();
  const auto back = m.release();
  REQUIRE_FALSE(back);
  CHECK_MESSAGE(base::contains(back.error().message, "older"), back.error().message);
  CHECK(m.sent.empty());

  Moderated n;
  n.hands_in("hops");
  n.refusal = "https://library.example/api/release answers with 409: the library has catalogue 7";
  const auto no = n.release();
  REQUIRE_FALSE(no);
  CHECK_MESSAGE(base::contains(no.error().message, "catalogue 7"), no.error().message);
}

TEST_CASE("bundle: a block that lacks something, or that needs words the library does not have, is no file to hand in") {
  Moderated m;
  m.ann.block("hops", 1, "def next(): ...\n", "ann");
  auto c = m.ann.read();
  shop::Catalogue nothing;  // a library without the word next_number
  const auto strange = shop::bundle(nothing, *c.find("hops"));
  REQUIRE_FALSE(strange);
  CHECK_MESSAGE(base::contains(strange.error().message, "next_number"), strange.error().message);
  fs::remove(m.ann.ours / "hops/about.md");
  c = m.ann.read();
  const auto bare = shop::bundle(m.brought(), *c.find("hops"));
  REQUIRE_FALSE(bare);
  CHECK_MESSAGE(base::contains(bare.error().message, "about.md"), bare.error().message);
}

TEST_CASE("release: a file somebody handed in is a node in a folder, one that is no block or leads out of it is refused") {
  Moderated m;
  const auto text = m.hands_in("hops");
  test::TempDir at("unpacked");
  const auto id = shop::unpack(text, at.path());
  REQUIRE_MESSAGE(id, (id ? "" : id.error().message));
  CHECK(*id == "hops");
  shop::Catalogue c;
  shop::add_folder(c, at.path());
  REQUIRE(c.find("hops") != nullptr);
  CHECK(c.find("hops")->full_name() == "ann/hops");
  CHECK_FALSE(shop::unpack("no zip", at.path()));
  CHECK_FALSE(shop::unpack(packed_anew(text, [](Files& f) { f["../../out.py"] = "x = 1\n"; }), at.path()));
  CHECK_FALSE(shop::unpack(packed_anew(text, [](Files& f) { f["node.ksl"] = base::replace_all(f["node.ksl"], "@node hops", "@node ../out"); }), at.path()));
  CHECK_FALSE(shop::unpack(packed_anew(text, [](Files& f) { f["python/hops.py"] = "\xFF\xFE"; }), at.path()));
}

TEST_CASE("release: an archive another program packed is the one everybody gets, byte for byte") {
  Moderated m;
  const auto text = m.hands_in("hops");
  auto other = text;
  const auto list = other.find("PK\x01\x02");
  other[list + 12] = other[10] = 1;  // another time of the first file, in the list and in front of it
  REQUIRE(other != text);
  m.approved = json::array();
  m.approve("ann/hops", 1, other);
  const auto r = m.release();
  REQUIRE_MESSAGE(r, r.error().message);
  CHECK(r->blocks == std::vector<std::string>{"ann/hops 1"});
  m.laid();
  CHECK(test::read(m.site / "blocks/ann/hops/1.zip") == other);
  const auto u = m.update();
  REQUIRE(u);
  CHECK(u->added == std::vector<std::string>{"hops 1"});
}

TEST_CASE("release: what waits for a signature is told to the window and read there") {
  const shop::Waiting w{.blocks = {{.name = "ann/steps", .version = 2, .before = 1, .sha256 = "ab", .purpose = "counts", .ru = "считает", .rights = {"files"}, .files = 5, .changed = 2, .tests = "hold", .by = "bob", .adds = {"python.redis"}, .touched = {"about.md"}}}, .left = {"bob/hops 1: no"}, .done = {"cy/x 3"}};
  const auto text = shop::waiting_json(w);
  CHECK_FALSE(base::contains(text, "\n"));
  CHECK(shop::waiting_from(text) == w);
  CHECK(shop::waiting_from("nothing") == shop::Waiting{});
}

TEST_CASE("release: a version of the moderator's own that breaks a block of the library is not signed (ADR 0125)") {
  Moderated m;
  m.block("strides", 1, "def next(): ...\n", "karkas", "take    steps\n");
  m.published({"strides"});
  m.block("steps", 2);
  m.broken = "strides python: 1 test fails";
  const auto no = m.release({"steps"});
  REQUIRE_FALSE(no);
  CHECK(no.error().message == m.broken);
  CHECK(m.beside == std::vector<std::string>{"steps 2 strides"});
  CHECK(m.sent.empty());
  m.broken.clear();
  REQUIRE(m.release({"steps"}));
  CHECK(m.sent.size() == 1);
}
