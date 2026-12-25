#pragma once
// Test helpers of kk_hsgm: an Input made by hand, and wavkit with recorded test results.
#include <cstdint>
#include <memory>
#include <string>

#include "kk/analysis/index.hpp"
#include "kk/hsgm/input.hpp"
#include "kk/project/state.hpp"
#include "kk/test/support.hpp"

namespace kk::hsgm::test {

struct Make {
  Input in;
  // Parent and depth come from the id; a parent must be added before its children.
  Make& block(const std::string& id, const std::string& kind);
  Make& link(const std::string& kind, const std::string& src, const std::string& dst,
             const std::string& src_port = "", const std::string& dst_port = "");
  // A test file of `block`: kind "contract" | "unit" | "integration" (then `block` is a group).
  Make& suite(const std::string& block, const std::string& kind);
  Make& result(const std::string& block, project::TestCounts contract, project::TestCounts unit = {},
               project::TestCounts integration = {}, bool fresh = true, bool build_failed = false, std::int64_t ts = 0);
  Make& drift(const std::string& block, const std::string& code);
  Make& external(const std::string& block);  // an imported block
  Make& inv(const std::string& block, const std::string& text);
  Make& test_case(const std::string& block, const std::string& name);
  Make& run(const std::string& role, const std::string& block, double cost_usd, std::int64_t input_tokens = 0,
            bool session_cost = false);
};

// wavkit with the recorded state of libs/index/tests/views_test.cpp: every code block passes its inv
// count, stream.ring fails one of its three contract tests, blocks without inv pass one unit test.
struct Wavkit {
  kk::test::FixtureCopy p{"wavkit"};
  std::unique_ptr<analysis::Index> idx;
  Input in;  // gather(*idx) after update()
  Wavkit();
};

}  // namespace kk::hsgm::test
