// Pins (docs/adr/0059).
#include <doctest/doctest.h>

#include <filesystem>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"
#include "kk/test/support.hpp"

using namespace kk;

namespace {

project::Schema wavkit(const std::filesystem::path& root) {
  auto s = project::load_schema(root);
  REQUIRE_MESSAGE(s, (s ? "" : s.error().str()));
  return *s;
}

}  // namespace

TEST_CASE("pins: a pins file parses and writes back the same") {
  const std::string text =
      "@pin P1\n"
      "by      organizer\n"
      "since   2026-12-14\n"
      "nested  yes\n"
      "until   T-0042\n"
      "text    Make models only through the MeshForge API, never in code.\n"
      "\n"
      "@pin P3\n"
      "by      me\n"
      "since   2026-12-14\n"
      "nested  no\n"
      "text    \"Mind the # in issue #12\"\n";
  auto pins = project::parse_pins(text, "pins.ksl");
  REQUIRE_MESSAGE(pins, (pins ? "" : pins.error().str()));
  REQUIRE(pins->size() == 2);
  CHECK((*pins)[0].nested);
  CHECK((*pins)[0].until == "T-0042");
  CHECK((*pins)[1].text == "Mind the # in issue #12");
  CHECK(project::write_pins(*pins) == text);
}

TEST_CASE("pins: broken pins files are refused with E11") {
  CHECK(project::parse_pins("@pin X1\ntext a\n", "p").error().code == "E11");
  CHECK(project::parse_pins("@pin P1\nby me\n", "p").error().code == "E11");                  // no text
  CHECK(project::parse_pins("@pin P1\nnested maybe\ntext a\n", "p").error().code == "E11");
  CHECK(project::parse_pins("@pin P1\nuntil tomorrow\ntext a\n", "p").error().code == "E11");
  CHECK(project::parse_pins("@pin P1\ncolor red\ntext a\n", "p").error().code == "E11");
  CHECK(project::parse_pins("@pin P1\ntext a\n@pin P1\ntext b\n", "p").error().code == "E11");
  CHECK(project::parse_pins("@block x\ntext a\n", "p").error().code == "E11");
}

TEST_CASE("pins: an agent gets its block's pins and the nested pins above it, never another block's") {
  test::FixtureCopy p{"wavkit"};
  auto s = wavkit(p.path());
  project::PinEntry group;
  group.text = "the whole dsp group: no heap allocation in process()";
  REQUIRE(project::add_pin(s, "dsp", group));
  project::PinEntry nested;
  nested.text = "every block of dsp: floats only";
  nested.nested = true;
  REQUIRE(project::add_pin(s, "dsp", nested));
  project::PinEntry own;
  own.text = "echo: keep the delay line size a power of two";
  REQUIRE(project::add_pin(s, "dsp.echo", own));
  project::PinEntry project;
  project.text = "project-wide: English identifiers";
  project.nested = true;
  REQUIRE(project::add_pin(s, "", project));

  auto leaf = project::pins_for(s, "dsp.echo");
  REQUIRE(leaf.size() == 3);  // own, nested of dsp, nested of the project
  CHECK(leaf[0].block == "dsp.echo");
  CHECK(leaf[1].block == "dsp");
  CHECK(leaf[1].pin.text == "every block of dsp: floats only");
  CHECK(leaf[2].block.empty());

  auto grp = project::pins_for(s, "dsp");
  CHECK(grp.size() == 3);  // both of dsp + the project's nested one

  auto other = project::pins_for(s, "io.reader");
  REQUIRE(other.size() == 1);  // only the project's nested pin
  CHECK(other[0].block.empty());

  auto section = project::pinned_section("dsp.echo", leaf);
  CHECK(base::contains(section, "--- pinned for dsp.echo"));
  CHECK(base::contains(section, "P1 by me: echo: keep the delay line size a power of two"));
  CHECK(base::contains(section, "(on dsp)"));
  CHECK(base::contains(section, "report needs_info and name the pin"));
  CHECK(project::pinned_section("io.writer", {}).empty());
}

TEST_CASE("pins: limits, edit, remove and the release when a ticket closes") {
  test::FixtureCopy p{"wavkit"};
  auto s = wavkit(p.path());
  project::PinEntry pin;
  pin.text = "x";
  for (int i = 0; i < 5; ++i) REQUIRE(project::add_pin(s, "stream.ring", pin));
  CHECK_FALSE(project::add_pin(s, "stream.ring", pin));  // a sixth one
  project::PinEntry big;
  big.text = std::string(401, 'a');
  CHECK_FALSE(project::add_pin(s, "io.reader", big));
  big.text = "two\nlines";
  CHECK_FALSE(project::add_pin(s, "io.reader", big));
  CHECK_FALSE(project::add_pin(s, "no.such", pin));

  REQUIRE(project::edit_pin(s, "stream.ring", 2, "changed"));
  CHECK(project::load_pins(s, "stream.ring")->at(1).text == "changed");
  REQUIRE(project::remove_pin(s, "stream.ring", 2));
  CHECK(project::load_pins(s, "stream.ring")->size() == 4);
  CHECK_FALSE(project::remove_pin(s, "stream.ring", 2));

  project::PinEntry temp;
  temp.text = "only while T-0007 runs";
  temp.until = "T-0007";
  REQUIRE(project::add_pin(s, "io.reader", temp));
  auto released = project::release_pins(s, "T-0007");
  CHECK(released == std::vector<std::string>{"io.reader#P1"});
  CHECK_FALSE(std::filesystem::exists(project::pins_file(s, "io.reader")));  // the last pin: the file is gone

  CHECK(project::parse_pin_ref("dsp.echo#P2") == std::make_optional(std::make_pair(std::string("dsp.echo"), 2)));
  CHECK(project::parse_pin_ref("#P1") == std::make_optional(std::make_pair(std::string(), 1)));
  CHECK(project::parse_pin_ref("root#P1") == std::make_optional(std::make_pair(std::string(), 1)));
  CHECK_FALSE(project::parse_pin_ref("dsp.echo"));
  CHECK(project::pin_ref("", 3) == "#P3");
}

TEST_CASE("pins: check reports broken files, limits and expired pins") {
  test::FixtureCopy p{"wavkit"};
  auto s = wavkit(p.path());
  test::write(project::pins_file(s, "io.writer"), "@pin P1\nfoo bar\n");
  std::string many;
  for (int i = 1; i <= 6; ++i) many += "@pin P" + std::to_string(i) + "\ntext x\n";
  test::write(project::pins_file(s, "mix"), many);
  test::write(project::pins_file(s, "dsp.gain"), "@pin P1\nuntil 2026-01-01\ntext old\n\n@pin P2\nuntil T-0001\ntext t\n");
  auto issues = project::check_pins(s, [](std::string_view t) { return t == "T-0001"; }, "2026-12-14");
  auto has = [&](const char* code, const char* block) {
    return std::any_of(issues.begin(), issues.end(), [&](const project::Issue& i) { return i.code == code && i.block == block; });
  };
  CHECK(has("E11", "io.writer"));
  CHECK(has("W10", "mix"));
  CHECK(std::count_if(issues.begin(), issues.end(), [](const project::Issue& i) { return i.code == "W11"; }) == 2);
}

TEST_CASE("pins: a pinned tool is written back, named to the agents and checked (ADR 0068)") {
  kk::test::FixtureCopy p{"wavkit"};
#ifdef _WIN32
  const std::string tool = "tools/tone.cmd";  // Windows runs a file by its extension: there is no mode to set
#else
  const std::string tool = "tools/tone.sh";
#endif
  auto schema = project::load_schema(p.path());
  REQUIRE(schema);
  project::PinEntry pin;
  pin.text = "make the test tones only with " + tool;
  pin.tool = tool;
  REQUIRE(project::add_pin(*schema, "dsp.echo", pin));
  auto back = project::load_pins(*schema, "dsp.echo");
  REQUIRE(back);
  CHECK(back->at(0).tool == tool);
  CHECK(base::contains(project::pinned_section("dsp.echo", project::pins_for(*schema, "dsp.echo")), "run_tool: " + tool));
  auto has_w13 = [&] {
    for (const auto& i : project::check_pins(*schema, {}, "2026-12-15")) {
      if (i.code == "W13") return true;
    }
    return false;
  };
  CHECK(has_w13());  // missing
#ifdef _WIN32
  REQUIRE(base::write_file(p.path() / tool, "@echo tone %1\r\n"));
#else
  REQUIRE(base::write_file(p.path() / tool, "#!/bin/sh\necho tone \"$1\"\n"));
  CHECK(has_w13());  // not executable
  std::filesystem::permissions(p.path() / tool, std::filesystem::perms::owner_all);
#endif
  CHECK_FALSE(has_w13());
  const auto leaves = [&](const std::string& path) { return base::contains(project::pin_tool_problem(p.path(), path), "is not a path inside the project"); };
  CHECK(leaves("../outside.sh"));
  CHECK(leaves("/bin/sh"));
#ifdef _WIN32
  for (const std::string path : {"\\bin\\sh", "C:\\bin\\sh", "C:sh", "\\\\server\\share\\sh"}) CHECK_MESSAGE(leaves(path), path);  // T-0005
#endif
}
