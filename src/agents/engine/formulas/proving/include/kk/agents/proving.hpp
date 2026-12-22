#pragma once
// Tests as proofs of guarantees (docs/adr/0095): a model says which guarantees a test checks and by which lines, the program
// looks whether these lines are there, ran and check something; a tester writes tests for guarantees that have none.
#include <string>
#include <vector>

#include "kk/agents/desk.hpp"
#include "kk/agents/proving_options.hpp"
#include "kk/base/error.hpp"
#include "kk/models/tokens.hpp"

namespace kk::agents {

struct Linked {
  struct Proof {
    std::string ref, test;             // "lib.ring:put.G1", the name of the test
    std::vector<std::string> asserts;  // "tests/ring_test.cpp:13-14"
  };
  std::string text;
  std::vector<Proof> proofs;  // written to the cards, by guarantee
  models::Tokens tokens;
  double cost = 0;
};
// By the map of the last `karkas spec tests`: each test that passes on the code as it is, with the guarantees whose evidence it
// runs. A test a model saw once is asked about again only when it or these guarantees changed.
Result<Linked> link_tests(Desk& desk, const ProvingOptions& o);
// Which tests, how many tokens, the price. Nothing is asked and nothing written.
Result<std::string> link_estimate(Desk& desk, const ProvingOptions& o);

// A tester who does not see the code of the block writes tests for its guarantees without one. A test that fails on the code as
// it is becomes a bug for the human, neither is changed.
Result<std::string> prove(Desk& desk, const std::string& block);

}  // namespace kk::agents
