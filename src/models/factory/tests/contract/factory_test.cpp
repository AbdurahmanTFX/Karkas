#include <doctest/doctest.h>

#include <string>
#include <utility>

#include "kk/models/factory.hpp"
#include "kk/models/provider.hpp"
#include "kk/project/config.hpp"
#include "kk/test/http.hpp"

using namespace kk;
using namespace kk::test;

namespace {

project::ModelTier tier(std::string provider, std::string model, std::string base) {
  project::ModelTier t;
  t.provider = std::move(provider);
  t.model = std::move(model);
  t.base_url = std::move(base);
  return t;
}

}  // namespace

TEST_CASE("llm: provider factory and fallback families") {
  project::Config cfg;
  Capture cap;
  auto bad = models::make_provider(tier("anthropic", "", ""), cfg, cap);
  CHECK_FALSE(bad);
  auto unknown = models::make_provider(tier("gemini", "x", ""), cfg, cap);
  CHECK_FALSE(unknown);
  auto local = models::make_provider(tier("openai_compat", "qwen", "http://localhost:11434/v1"), cfg, cap);
  REQUIRE(local);
  CHECK((*local)->name() == "openai_compat");
  CHECK(models::supports_default_fallback("claude-opus-5-5"));
  CHECK(models::supports_default_fallback("claude-sonnet-5-5"));
  CHECK_FALSE(models::supports_default_fallback("claude-haiku-5-5"));
}
