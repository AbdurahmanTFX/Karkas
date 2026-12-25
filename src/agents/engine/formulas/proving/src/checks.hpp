#pragma once
// What a model says of a test, compared with the test.
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/build/coverage.hpp"

namespace kk::agents {

Tool links_tool();

// Does this code decide whether a test passes? By the words frameworks, plain programs and scripts use for it.
bool decides(const std::string& path, std::string_view code);

struct Link {
  std::string claim;
  std::vector<std::string> asserts;
};
// Reads the answer into `links`; what is wrong with it, "" when nothing is. Only guarantees of `claims` may be named, and lines of
// the test that ran and check something.
std::string links_of(const nlohmann::json& answer, const std::vector<std::string>& claims, const build::TestFacts& test, const std::vector<build::TestCode>& code, std::vector<Link>& links);

}  // namespace kk::agents
