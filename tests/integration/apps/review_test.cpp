// karkas spec review and karkas check --base as a person types them: a commit beside the files as they are.
#include <doctest/doctest.h>

#include <filesystem>
#include <regex>
#include <string>
#include <vector>

#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/test/git_repo.hpp"
#include "kk/test/support.hpp"

using namespace kk;

#ifndef _WIN32
TEST_CASE("review: a commit takes what the index of the project knows, only the files that differ are read (ADR 0099)") {
  test::FixtureCopy p("wavkit");
  test::write(p / ".gitignore", ".karkas/index.db*\n.karkas/karkas.log\n");
  test::write(p / "words.ksl", "@words toy\ntype frame \"a sample of both channels\"\n");
  test::write(p / "formula.json", R"j({"gives": [{"claim": "reads(frame)", "evidence": ["Ring::pop"]}]})j");
  const auto karkas = [&](const std::string& args) {
    base::RunOptions o;
    o.argv = base::shell_argv(std::string("exec '") + KK_KARKAS + "' " + args + " 2>&1");
    o.cwd = p.path();
    const auto r = base::run(o);
    REQUIRE(r);
    return r->output;
  };
  // How many files each index read that was brought up to date.
  const auto read = [&](const std::string& args) {
    const auto text = karkas("-v " + args);
    std::vector<int> out;
    static const std::regex line(R"((\d+) files, (\d+) analyzed)");
    for (std::sregex_iterator it(text.begin(), text.end(), line), end; it != end; ++it) out.push_back(std::stoi((*it)[2]));
    CHECK_MESSAGE(!out.empty(), text);
    return out;
  };
  (void)karkas("spec divide stream.ring");
  const auto written = karkas("spec write stream.ring:ring formula.json");
  REQUIRE_MESSAGE(base::contains(written, "stream.ring:ring.G1"), written);
  test::git(p.path(), {"init", "-q", "-b", "main"});
  test::commit(p.path(), "as it was");
  const auto edit = [&](const std::string& path) { test::write(p / path, test::read(p / path) + "\n// a word\n"); };

  edit("blocks/stream/ring/impl/ring.cpp");
  CHECK(read("spec review") == std::vector<int>{1, 0});  // the file as it is, and the commit
  edit("blocks/mix/api/mix.hpp");
  CHECK(read("check --base HEAD") == std::vector<int>{1, 0});
  test::commit(p.path(), "two words");
  CHECK(read("spec review HEAD~1..HEAD") == std::vector<int>{0, 0});
  // Without an index of the project the second commit takes what the first one read.
  for (const char* end : {"", "-wal", "-shm"}) std::filesystem::remove(p / (std::string(".karkas/index.db") + end));
  const auto both = read("spec review HEAD~1..HEAD");
  REQUIRE(both.size() == 2);
  CHECK(both[0] > 10);
  CHECK(both[1] == 2);
}
#endif
