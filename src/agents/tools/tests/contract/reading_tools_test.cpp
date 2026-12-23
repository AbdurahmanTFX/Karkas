#include <doctest/doctest.h>

#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/agents/reading_tools.hpp"
#include "kk/base/text.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;
using json = nlohmann::json;

TEST_CASE("reading tools: every file of the project can be read, listed and searched, none written (ADR 0098)") {
  const test::FixtureCopy p("wavkit");
  test::write(p / ".env", "SECRET=1\n");
  test::write(p / ".karkas/secret.txt", "x\n");
  const auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  const auto host = agents::reading_tools(*schema);
  std::vector<std::string> names;
  for (const auto& t : host->tools()) {
    names.push_back(t.name);
    CHECK_MESSAGE(!base::contains(t.description, "your block"), t.description);
    CHECK(json::accept(t.schema_json));
  }
  std::ranges::sort(names);
  CHECK(names == std::vector<std::string>{"grep", "list_dir", "read_file"});
  const auto call = [&](const std::string& name, const json& in) { return host->call({"1", name, in.dump()}); };
  const auto file = call("read_file", {{"path", "blocks/stream/ring/impl/ring.cpp"}});
  CHECK_FALSE(file.is_error);
  CHECK(file.content == test::read(p / "blocks/stream/ring/impl/ring.cpp"));
  CHECK(base::contains(call("list_dir", {{"path", "blocks/stream"}}).content, "ring/"));
  CHECK(base::contains(call("grep", {{"pattern", "@block stream.ring"}}).content, "blocks/stream/ring/block.ksl:1"));
  for (const char* path : {".env", ".karkas/secret.txt", "../other", "/etc/passwd"}) {
    CHECK_MESSAGE(call("read_file", {{"path", path}}).is_error, path);
  }
  const auto card = test::read(p / "blocks/mix/block.ksl");
  for (const char* tool : {"write_file", "edit_file", "build", "test", "report"}) {
    const auto r = call(tool, {{"path", "blocks/mix/block.ksl"}, {"content", "gone"}, {"old", "mix"}, {"new", "gone"}, {"status", "done"}});
    CHECK_MESSAGE(r.is_error, tool);
    CHECK_FALSE(r.terminal);
  }
  CHECK(test::read(p / "blocks/mix/block.ksl") == card);
}
