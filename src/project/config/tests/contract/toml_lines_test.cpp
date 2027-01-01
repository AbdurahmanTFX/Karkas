// karkas.toml line by line (toml_lines.hpp), and one setting changed in a file a person wrote in their own way.
#include <doctest/doctest.h>

#include <string>

#include "kk/project/config.hpp"
#include "kk/project/toml_lines.hpp"

using namespace kk;

TEST_CASE("toml lines: each says its table and its key, and whether it belongs to the value above it") {
  const std::string text =
      "top = 1\n[ models . \"strong\" ] # the best\n  \"model\" = 'a'\n# key = 2\n\n[test]\ncommand = \"\"\"\n[project]\nkey = 1\n\"\"\"\nlist = [ # ]\n  \"]\", '\"',\n  [1],\n]\nsay = \"a \\\" # b\" # c\n[[many]]\nx = '''one''' \n";
  const auto lines = project::toml_lines(text);
  REQUIRE(lines.size() == 17);
  std::string said;
  for (const auto& l : lines) said += (l.header ? "H" : l.goes_on ? "+" : l.key.empty() ? "-" : l.key) + " ";
  CHECK(said == "top H model - - H command + + + list + + + say H x ");
  CHECK(lines[0].section.empty());
  CHECK(lines[1].section == "models.strong");
  CHECK(lines[2].section == "models.strong");
  CHECK(lines[7].section == "test");
  CHECK(lines[14].section == "test");
  CHECK(lines[16].section.empty());  // of no table that has one place
  CHECK(project::toml_text(lines) == text);
  CHECK(project::toml_lines("").empty());
  CHECK(project::toml_text(project::toml_lines("a = 1")) == "a = 1\n");
}

TEST_CASE("config: a setting is written into a file as its person wrote it (T-0034)") {
  const std::string text =
      "[project]\r\n  lang = \"cpp\"\r\n  \"build_command\" = \"\"\"\r\n    one\r\n[test]\r\n    two\"\"\"   # mine\r\n\r\n[done]\r\n\tpages = [\r\n\t  \"a\",\r\n\t]\r\n";
  const auto set = project::set_config_value(text, "test", "command", "make test");
  REQUIRE_MESSAGE(set, (set ? "" : set.error().str()));
  CHECK(*set == text + "\r\n[test]\r\ncommand = \"make test\"\r\n");
  const auto other = project::set_config_value(text, "project", "build_command", "make");
  REQUIRE_MESSAGE(other, (other ? "" : other.error().str()));
  CHECK(*other == "[project]\r\n  lang = \"cpp\"\r\nbuild_command = \"make\"\r\n\r\n[done]\r\n\tpages = [\r\n\t  \"a\",\r\n\t]\r\n");
  const auto gone = project::set_config_value(text, "project", "build_command", std::nullopt);
  REQUIRE(gone);
  CHECK(*gone == "[project]\r\n  lang = \"cpp\"\r\n\r\n[done]\r\n\tpages = [\r\n\t  \"a\",\r\n\t]\r\n");
  const auto beside = project::set_config_value(text, "done", "wait", std::nullopt);
  REQUIRE(beside);
  CHECK(*beside == text);
  CHECK(project::remove_config_section(text, "test") == text);  // there is none, only a word in a text
}

TEST_CASE("config: a section goes alone, without the lists and the words behind it") {
  const std::string before = "model = \"x\"\n\n", after = "[[skills.config]]\npath = \"a\"\n\n# my other servers, do not touch\n[mcp_servers.github]\nurl = \"b\"\n";
  const std::string ours = "[mcp_servers.karkas]\ncommand = \"karkas\"\nargs = [\n  \"mcp\",\n]\n";
  CHECK(project::remove_config_section(before + ours + "\n" + after, "mcp_servers.karkas") == before + after);
  CHECK(project::remove_config_section(before + ours + "\n# mine\n" + after, "mcp_servers.karkas") == before + "# mine\n" + after);
  CHECK(project::remove_config_section(before + ours, "mcp_servers.karkas") == before);
  CHECK(project::remove_config_section(before + ours + "\n# the last word\n", "mcp_servers.karkas") == before + "# the last word\n");
}
