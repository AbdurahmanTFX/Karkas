// The choice of nodes by their guarantees (docs/adr/0096).
#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/claim.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/lattice.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using shop::Fit;

namespace {

// box and shelf do nearly the same, a clerk works with a box, the hall is a kit.
const shop::Catalogue& toys() {
  static const shop::Catalogue c = [] {
    test::TempDir dir;
    auto file = [&](const std::string& path, const std::string& text) { test::write(dir / path, text); };
    file("words.ksl",
         "@words toys\ntype thing \"t\"\ntype parcel is=thing \"p\"\ntype heavy_parcel is=parcel \"h\"\ntype jewel is=thing \"j\"\ntype parcel_count \"c\"\n"
         "type ticket \"t\"\ntype stranger \"s\"\ncond expired \"e\"\ncond full \"f\"\ncond closed \"c\"\n");
    auto node = [&](const std::string& id, const std::string& takes, const std::vector<std::string>& claims) {
      std::string text = "@node " + id + "\nru x\n" + (takes.empty() ? "" : "take " + takes + "\n") + "\n@block " + id + "\npurpose p\nkind leaf\nfn f()\n";
      for (std::size_t i = 0; i < claims.size(); ++i) text += "give " + id + ".G" + std::to_string(i + 1) + " " + claims[i] + " ev=f\n";
      file(id + "/node.ksl", text);
    };
    node("box", "", {"keeps(parcel)", "drops(parcel) @expired", "limits(parcel_count)"});
    node("shelf", "", {"keeps(parcel)", "drops(parcel) @expired"});
    node("safe", "", {"keeps(jewel)", "drops(jewel) @closed"});
    node("clerk", "box", {"verifies(ticket)"});
    node("guard", "", {"rejects(stranger)"});
    file("hall/node.ksl", "@node hall\nru x\npurpose all of it\ntake clerk guard\n");
    shop::Catalogue out;
    shop::add_folder(out, dir.path());
    REQUIRE_MESSAGE(out.problems.empty(), base::join(out.problems, "\n"));
    return out;
  }();
  return c;
}

std::vector<project::Claim> claims(const std::vector<std::string>& texts) {
  std::vector<project::Claim> out;
  for (const auto& t : texts) out.push_back(*project::parse_claim(t));
  return out;
}

// "clerk[box clerk]; ..." : the choice and the blocks that come.
std::string options(const shop::Choice& c) {
  std::vector<std::string> out;
  for (const auto& o : c.options) out.push_back(base::join(o.nodes, "+") + "[" + base::join(o.blocks, " ") + "]");
  return base::join(out, "; ");
}
std::string pick(const std::vector<std::string>& needs) { return options(shop::pick(toys(), claims(needs))); }

std::string text(const shop::Family& f) {
  std::vector<std::string> shares;
  for (const auto& s : f.shares) shares.push_back(s.claim.str() + " = " + base::join(s.gives, " "));
  return base::join(f.nodes, " ") + ": " + base::join(shares, "; ");
}

}  // namespace

TEST_CASE("lattice: a need one node gives") {
  const auto c = shop::pick(toys(), claims({"rejects(stranger)"}));
  CHECK(options(c) == "guard[guard]");
  REQUIRE(c.options.size() == 1);
  REQUIRE(c.options[0].covers.size() == 1);
  CHECK(c.options[0].covers[0].give == "guard.G1");
  CHECK(c.options[0].covers[0].fit == Fit::Exact);
  CHECK(c.options[0].also.empty());
  CHECK(c.open.empty());
  CHECK_FALSE(c.cut);
}

TEST_CASE("lattice: of nodes that all give it the one that brings the least unasked stands first") {
  const auto c = shop::pick(toys(), claims({"keeps(parcel)"}));
  CHECK(options(c) == "shelf[shelf]; box[box]");
  CHECK(c.options[0].also == std::vector<std::string>{"shelf.G2"});
  CHECK(c.options[1].also == std::vector<std::string>{"box.G2", "box.G3"});
}

TEST_CASE("lattice: the smallest choice for several needs") {
  CHECK(pick({"keeps(parcel)", "rejects(stranger)"}) == "guard+shelf[guard shelf]; box+guard[box guard]");
  // A clerk brings a box along: no shelf is needed beside it, and the box is not named again.
  CHECK(pick({"verifies(ticket)", "keeps(parcel)"}) == "clerk[box clerk]");
  CHECK(pick({"keeps(parcel)", "verifies(ticket)"}) == "clerk[box clerk]");
  CHECK(pick({"keeps(parcel)", "limits(parcel_count)"}) == "box[box]");
  // A kit is a list of nodes, nobody gets it for asking.
  CHECK(pick({"verifies(ticket)", "rejects(stranger)"}) == "clerk+guard[box clerk guard]");
}

TEST_CASE("lattice: a claim that gives more, and one that gives it for one kind only") {
  const auto more = shop::pick(toys(), claims({"keeps(heavy_parcel)"}));
  CHECK(options(more) == "shelf[shelf]; box[box]");
  CHECK(more.options[0].covers[0].fit == Fit::Stronger);
  const auto kind = shop::pick(toys(), claims({"keeps(thing)"}));
  CHECK(options(kind) == "safe[safe]; shelf[shelf]; box[box]");
  CHECK(kind.options[0].covers[0].fit == Fit::Kind);
  CHECK(kind.options[0].covers[0].claim.str() == "keeps(jewel)");
  CHECK(kind.open.empty());
}

TEST_CASE("lattice: the conditions of a guarantee count") {
  CHECK(pick({"drops(parcel) @expired"}) == "shelf[shelf]; box[box]");
  CHECK(pick({"drops(parcel) @expired @full"}) == "shelf[shelf]; box[box]");
  const auto always = shop::pick(toys(), claims({"drops(parcel)", "rejects(stranger)"}));
  CHECK(options(always) == "guard[guard]");
  REQUIRE(always.open.size() == 1);
  CHECK(always.open[0].str() == "drops(parcel)");
  REQUIRE(always.closest.size() == 2);
  CHECK(always.closest[0].give == "box.G2");
  CHECK(always.closest[0].fit == Fit::Near);
  CHECK(always.closest[1].give == "shelf.G2");
  REQUIRE(always.options[0].covers.size() == 1);
  CHECK(always.options[0].covers[0].need.str() == "rejects(stranger)");
}

TEST_CASE("lattice: the guarantee of one node that is the closest to a need") {
  const auto cover = [](const std::string& node, const std::string& need) {
    const auto c = shop::cover_of(toys(), *toys().find(node), *project::parse_claim(need));
    REQUIRE((!c || c->node == node));
    return c ? std::pair(c->give, c->fit) : std::pair(std::string("nothing"), Fit::Near);
  };
  CHECK(cover("box", "keeps(parcel)") == std::pair(std::string("box.G1"), Fit::Exact));
  CHECK(cover("box", "keeps(heavy_parcel)") == std::pair(std::string("box.G1"), Fit::Stronger));
  CHECK(cover("safe", "keeps(thing)") == std::pair(std::string("safe.G1"), Fit::Kind));
  // Only while it is expired: no choice is offered for that, but it is the closest there is.
  CHECK(cover("shelf", "drops(parcel)") == std::pair(std::string("shelf.G2"), Fit::Near));
  CHECK(cover("guard", "keeps(parcel)").first == "nothing");
  CHECK(cover("hall", "keeps(parcel)").first == "nothing");  // a kit gives nothing itself
}

TEST_CASE("lattice: what nobody gives is said, and nothing is offered for it") {
  const auto c = shop::pick(toys(), claims({"computes(ticket)"}));
  CHECK(c.options.empty());
  CHECK(c.open.size() == 1);
  CHECK(c.closest.empty());
  CHECK(shop::pick(toys(), {}).options.empty());
}

TEST_CASE("lattice: no more options than asked for") {
  const auto c = shop::pick(toys(), claims({"keeps(thing)"}), 2);
  CHECK(options(c) == "safe[safe]; shelf[shelf]");
  CHECK(c.cut);
}

TEST_CASE("lattice: only of the nodes that may be named, what one of them takes comes along") {
  const auto without = [](const std::string& out, const std::vector<std::string>& needs) {
    return shop::pick(toys(), claims(needs), 5, [&](const shop::Node& n) { return n.id != out; });
  };
  CHECK(options(without("shelf", {"keeps(parcel)"})) == "box[box]");
  CHECK(options(without("box", {"verifies(ticket)", "keeps(parcel)"})) == "clerk[box clerk]");
  const auto nobody = without("guard", {"rejects(stranger)"});
  CHECK(nobody.options.empty());
  CHECK(nobody.open.size() == 1);
  CHECK(nobody.closest.empty());
}

TEST_CASE("lattice: what a person writes as a need") {
  const auto ref = shop::need_of(toys(), "box.G2");
  REQUIRE(ref);
  CHECK(ref->str() == "drops(parcel) @expired");
  const auto claim = shop::need_of(toys(), " keeps( parcel ) ");
  REQUIRE(claim);
  CHECK(claim->str() == "keeps(parcel)");
  for (const auto& [text, says] : std::vector<std::pair<std::string, std::string>>{
           {"keeps(parce)", "parcel"}, {"box.G9", "box.G9"}, {"crate.G1", "crate.G1"}, {"keeps(parcel, ticket)", "keeps"}, {"keeps parcel", "keeps"}, {"", "claim"}}) {
    CAPTURE(text);
    const auto wrong = shop::need_of(toys(), text);
    REQUIRE_FALSE(wrong);
    CHECK_MESSAGE(base::contains(wrong.error().message, says), wrong.error().message);
  }
}

TEST_CASE("lattice: what nodes have in common in the most special words") {
  CHECK(text(shop::common(toys(), {"shelf", "box"})) == "box shelf: drops(parcel) @expired = box.G2 shelf.G2; keeps(parcel) = box.G1 shelf.G1");
  // Both drop things too, one when they are too old and one when it is closed: that is not the same.
  CHECK(text(shop::common(toys(), {"box", "safe"})) == "box safe: keeps(thing) = box.G1 safe.G1");
  CHECK(shop::common(toys(), {"box", "guard"}).shares.empty());
  CHECK(shop::common(toys(), {"box"}).shares.empty());
}

TEST_CASE("lattice: of two general words that fit as well the first by name is taken, in whatever order the lines name them") {
  test::TempDir dir;
  test::write(dir / "words.ksl", "@words toys\ntype shore \"s\"\ntype house \"h\"\ntype bank is=shore,house \"b\"\ntype wharf is=house,shore \"w\"\n");
  for (const std::string id : {"bank", "wharf"}) {
    test::write(dir / (id + "_office/node.ksl"), "@node " + id + "_office\nru x\n\n@block " + id + "_office\npurpose p\nkind leaf\nfn f()\ngive " + id + "_office.G1 keeps(" + id + ") ev=f\n");
  }
  shop::Catalogue c;
  shop::add_folder(c, dir.path());
  REQUIRE_MESSAGE(c.problems.empty(), base::join(c.problems, "\n"));
  CHECK(text(shop::common(c, {"bank_office", "wharf_office"})) == "bank_office wharf_office: keeps(house) = bank_office.G1 wharf_office.G1");
}

TEST_CASE("lattice: every family, the largest first") {
  std::vector<std::string> all;
  for (const auto& f : shop::families(toys())) all.push_back(text(f));
  CHECK(base::join(all, "\n") ==
        "box safe shelf: keeps(thing) = box.G1 safe.G1 shelf.G1\n"
        "box shelf: drops(parcel) @expired = box.G2 shelf.G2; keeps(parcel) = box.G1 shelf.G1");
}

TEST_CASE("lattice: the nodes of Karkas") {
  const auto c = shop::open_shop({}, {});
  CHECK(options(shop::pick(c, claims({"drops(session) @expired"}))) == "sessions[sessions]");
  const auto login = shop::pick(c, {*shop::need_of(c, "login.G1"), *shop::need_of(c, "sessions.G1")});
  CHECK(options(login) == "login[passwords sessions rate_limiter login]");
  // Whoever wants fewer requests gets the one that counts them, not a way to sign in that uses it.
  CHECK(options(shop::pick(c, claims({"limits(request)"}))) == "rate_limiter[rate_limiter]");
  // What is kept for a while and then dropped: several do it, each for its own things.
  const auto kept = shop::pick(c, claims({"drops(kept_thing) @expired"}));
  CHECK(kept.options.size() >= 3);
  for (const auto& o : kept.options) CHECK(o.covers[0].fit == Fit::Kind);
  const auto shared = shop::common(c, {"cache", "sessions", "idempotency"});
  CHECK(std::ranges::any_of(shared.shares, [](const auto& s) { return s.claim.str() == "drops(kept_thing) @expired"; }));
  CHECK(shop::families(c).size() >= 5);
}
