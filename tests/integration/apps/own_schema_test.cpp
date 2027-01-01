// Karkas is a Karkas project: its own cards are checked against its own code, and the layers of src/ depend downwards only
// (docs/adr/0094).
#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "kk/analysis/drift.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/validate.hpp"
#include "kk/test/support.hpp"

using namespace kk;

TEST_CASE("own schema: the cards have no errors and the code follows them") {
  auto schema = project::load_schema(test::source_dir());
  REQUIRE(schema);
  auto issues = project::check_schema(*schema);
  auto drift = analysis::check_drift(*schema);
  issues.insert(issues.end(), drift.begin(), drift.end());
  for (const auto& i : issues) {
    if (i.severity == 'E') FAIL_CHECK(i.str());
  }
}

TEST_CASE("own schema: a block links only its own layer and the ones below") {
  const std::vector<std::string> layers = {"base", "project", "analysis", "guarantees", "edit", "build", "shop", "models", "agents", "apps"};
  auto schema = project::load_schema(test::source_dir());
  REQUIRE(schema);
  auto layer = [&](const std::string& block) {
    auto it = std::find(layers.begin(), layers.end(), base::split(block, '.').front());
    REQUIRE_MESSAGE(it != layers.end(), "a block outside the layers: " << block);
    return it - layers.begin();
  };
  for (const auto& b : schema->blocks) (void)layer(b.id);
  for (const auto& l : schema->links()) {
    CHECK_MESSAGE(layer(l.dst_block) <= layer(l.src_block), l.src_block << " links " << l.dst_block << ", which is above it");
  }
}

// A system that has the library hides a missing link: its headers are found without it (src/analysis/facts, 2027-01-01).
TEST_CASE("own schema: a block links the libraries its own code includes") {
  const std::vector<std::pair<std::string, std::string>> libraries = {
      {"fmt/", "fmt::fmt"}, {"spdlog/", "spdlog::spdlog"}, {"toml++/", "tomlplusplus::tomlplusplus"}, {"CLI/", "CLI11::CLI11"}, {"reproc++/", "reproc++"}};
  std::size_t linked = 0;
  for (const auto& e : test::fs::recursive_directory_iterator(test::source_dir() / "src")) {
    if (e.path().filename() != "CMakeLists.txt") continue;
    auto own = test::read(e.path());
    for (auto at = own.find("TEST_LIBS"); at != std::string::npos; at = own.find("TEST_LIBS")) own.erase(at, own.find_first_of("\n)", at) - at);
    std::string code;
    for (const char* part : {"src", "include"}) {
      const auto dir = e.path().parent_path() / part;
      if (!test::fs::is_directory(dir)) continue;
      for (const auto& f : test::fs::recursive_directory_iterator(dir)) {
        if (f.is_regular_file() && (f.path().extension() == ".cpp" || f.path().extension() == ".hpp")) code += test::read(f.path());
      }
    }
    for (const auto& [header, library] : libraries) {
      if (!base::contains(code, "#include <" + header)) continue;
      CHECK_MESSAGE(base::contains(own, library), e.path().string() << " does not link " << library << " for its own code");
      ++linked;
    }
  }
  CHECK(linked > 50);
}
