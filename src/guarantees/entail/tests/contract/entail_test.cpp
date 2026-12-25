#include <doctest/doctest.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/guarantees/entail.hpp"
#include "kk/test/toy_words.hpp"

using namespace kk;
using guarantees::claim_level;
using guarantees::Level;
using guarantees::Profile;

namespace {

const project::Words& words() {
  static const auto w = test::toy_words(R"(
    type data
    type block is=data
    type raw_block is=block
    type frame is=data
    type frame_header of=frame
    type magic of=frame_header
    type message is=data
    type user is=data
    cond multithread
    cond big_job is=multithread
    cond invalid_option
    cond valid_option not=invalid_option
    pred sends(in, out) is=communicates
    pred logs(in, out) is=communicates
    pred keeps_order(inv)
  )");
  return w;
}

using test::claim;

std::string level(std::string_view have, std::string_view want, const Profile& p = Profile::v11()) {
  const auto l = claim_level(words(), claim(have), claim(want), p);
  return l ? std::string(guarantees::to_string(*l)) : "none";
}
bool meets(std::string_view have, std::string_view want) { return guarantees::meets(words(), claim(have), claim(want)); }

}  // namespace

TEST_CASE("entail: an input may be more general, an output more special, an invariant neither") {
  // verifies(in what): who checks any data checks a block too.
  CHECK(level("verifies(block)", "verifies(block)") == "exact");
  CHECK(level("verifies(data)", "verifies(block)") == "plugin");
  CHECK(level("verifies(raw_block)", "verifies(block)") == "weaker");
  CHECK(level("verifies(user)", "verifies(block)") == "none");
  // builds(out what): who makes raw blocks makes blocks.
  CHECK(level("builds(raw_block)", "builds(block)") == "plugin");
  CHECK(level("builds(data)", "builds(block)") == "weaker");
  // An invariant is about this very thing.
  CHECK(level("keeps_order(block)", "keeps_order(block)") == "exact");
  CHECK(level("keeps_order(data)", "keeps_order(block)") == "weaker");
  CHECK(level("keeps_order(raw_block)", "keeps_order(block)") == "weaker");
  CHECK(level("keeps_order(frame_header)", "keeps_order(frame)") == "none");
}

TEST_CASE("entail: a part of the thing is less than the thing, a kind goes before a part") {
  CHECK(level("verifies(frame_header)", "verifies(frame)") == "part");
  CHECK(level("verifies(magic)", "verifies(frame)") == "part");  // a part of a part
  CHECK(level("builds(frame_header)", "builds(frame)") == "part");
  CHECK(level("verifies(frame)", "verifies(frame_header)") == "none");  // the whole says nothing of the part
}

TEST_CASE("entail: several arguments count together, the weakest one says the level") {
  CHECK(level("sends(data, frame)", "sends(block, data)") == "plugin");
  CHECK(level("sends(raw_block, frame)", "sends(block, data)") == "weaker");
  CHECK(level("parses(data, frame_header)", "parses(block, frame)") == "part");
  CHECK(level("parses(raw_block, frame_header)", "parses(block, frame)") == "none");  // a part and something weaker
  CHECK(level("parses(block)", "parses(block, frame)") == "none");
}

TEST_CASE("entail: predicates are kinds of each other") {
  CHECK(level("reports(message, user)", "communicates(message, user)") == "plugin");  // equal words, a more special predicate
  CHECK(level("communicates(message, user)", "reports(message, user)") == "weaker");
  CHECK(level("logs(message, user)", "sends(message, user)") == "related");
  CHECK(level("logs(message, frame)", "sends(message, user)") == "none");
  CHECK(level("verifies(message)", "builds(message)") == "none");
}

TEST_CASE("entail: conditions make a claim worth less, a condition that cannot hold shuts it out") {
  const auto& w = words();
  auto g = guarantees::guard(w, {}, {"multithread"});
  REQUIRE(g);
  CHECK(g->factor == 1.0);
  CHECK(g->held == 0);
  g = guarantees::guard(w, {"multithread"}, {"big_job"});  // the task is a special case of the claim's
  REQUIRE(g);
  CHECK(g->factor == 1.0);
  CHECK(g->held == 1);
  g = guarantees::guard(w, {"big_job"}, {"multithread"});
  REQUIRE(g);
  CHECK(g->factor == doctest::Approx(0.7));
  CHECK(g->foreign == std::vector<std::string>{"big_job"});
  g = guarantees::guard(w, {"big_job", "invalid_option"}, {"multithread"});
  REQUIRE(g);
  CHECK(g->factor == doctest::Approx(0.35));
  CHECK_FALSE(guarantees::guard(w, {"invalid_option"}, {"valid_option"}));
  CHECK_FALSE(guarantees::guard(w, {"valid_option"}, {"multithread", "invalid_option"}));
  // The prototype drops what it cannot relate and takes a relation of either direction for whole.
  g = guarantees::guard(w, {"big_job"}, {"multithread"}, Profile::legacy());
  REQUIRE(g);
  CHECK(g->factor == 1.0);
  CHECK_FALSE(guarantees::guard(w, {"invalid_option"}, {"multithread"}, Profile::legacy()));
}

TEST_CASE("entail: the prototype takes every argument for an output and knows no kinds of predicates") {
  const auto& old = Profile::legacy();
  CHECK(level("verifies(data)", "verifies(block)", old) == "weaker");
  CHECK(level("verifies(raw_block)", "verifies(block)", old) == "plugin");
  CHECK(level("reports(message, user)", "communicates(message, user)", old) == "none");
  CHECK(Profile::named("legacy") == &Profile::legacy());
  CHECK(Profile::named("v1.1") == &Profile::v11());
  CHECK(Profile::named("v9") == nullptr);
}

TEST_CASE("entail: a supplier meets a need when it gives at least that under no other condition") {
  CHECK(meets("verifies(data)", "verifies(block)"));
  CHECK(meets("verifies(data) when multithread", "verifies(block) when big_job"));
  CHECK_FALSE(meets("verifies(data) when big_job", "verifies(block)"));
  CHECK_FALSE(meets("verifies(data) when big_job", "verifies(block) when multithread"));
  CHECK_FALSE(meets("verifies(raw_block)", "verifies(block)"));
  CHECK_FALSE(meets("verifies(frame_header)", "verifies(frame)"));
}

TEST_CASE("entail: meeting a need goes on along a chain") {
  // If a meets b and b meets c, then a meets c: what lets a formula of parts be put together.
  const std::vector<std::string> preds = {"verifies", "builds", "keeps_order"};
  const std::vector<std::string> types = {"data", "block", "raw_block", "frame", "frame_header", "magic", "user"};
  const std::vector<std::string> conds = {"", " when multithread", " when big_job"};
  std::vector<project::Claim> all;
  for (const auto& p : preds) {
    for (const auto& t : types) {
      for (const auto& c : conds) all.push_back(claim(p + "(" + t + ")" + c));
    }
  }
  int chains = 0;
  for (const auto& a : all) {
    CHECK(guarantees::meets(words(), a, a));
    for (const auto& b : all) {
      if (!guarantees::meets(words(), a, b)) continue;
      for (const auto& c : all) {
        if (!guarantees::meets(words(), b, c)) continue;
        ++chains;
        CHECK_MESSAGE(guarantees::meets(words(), a, c), a.str(), " -> ", b.str(), " -> ", c.str());
      }
    }
  }
  CHECK(chains > 300);
}
