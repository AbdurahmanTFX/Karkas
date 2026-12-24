#include <doctest/doctest.h>

#include <chrono>
#include <cstddef>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/line_diff.hpp"
#include "kk/base/text.hpp"

using namespace kk;

namespace {

std::vector<std::string> lines_of(std::string_view text) {
  std::vector<std::string> out;
  for (std::size_t at = 0; at < text.size();) {
    const auto end = text.find('\n', at);
    out.emplace_back(text.substr(at, end - at));
    at = end == std::string_view::npos ? text.size() : end + 1;
  }
  return out;
}

// `text` with a comparison applied to it, as `patch` does it.
std::string patched(std::string_view text, std::string_view diff) {
  const auto old = lines_of(text);
  std::size_t at = 0;
  std::string out;
  for (const auto& line : lines_of(diff)) {
    const auto rest = line.substr(1);
    if (line.starts_with("@@ -")) {
      const auto comma = line.find(',');
      const auto first = std::stoul(line.substr(4, comma - 4));
      const auto count = std::stoul(line.substr(comma + 1));
      for (const auto until = count == 0 ? first : first - 1; at < until; ++at) out += old.at(at) + "\n";
    } else if (line[0] == '+') {
      out += rest + "\n";
    } else {
      if (at >= old.size() || old[at] != rest) return "does not fit";
      ++at;
      if (line[0] == ' ') out += rest + "\n";
    }
  }
  for (; at < old.size(); ++at) out += old[at] + "\n";
  return out;
}

}  // namespace

TEST_CASE("line diff: the lines that went and came with the lines around them, at their places") {
  CHECK(base::line_diff("a\nb\nc\nd\ne\n", "a\nb\nC\nd\ne\n", 1) == "@@ -2,3 +2,3 @@\n b\n-c\n+C\n d\n");
  CHECK(base::line_diff("a\nb\n", "a\nx\nb\n") == "@@ -1,2 +1,3 @@\n a\n+x\n b\n");
  CHECK(base::line_diff("a\nx\nb\n", "a\nb\n", 0) == "@@ -2,1 +1,0 @@\n-x\n");
}

TEST_CASE("line diff: texts of the same lines have nothing to show, a new or an emptied one is shown whole") {
  CHECK(base::line_diff("", "").empty());
  CHECK(base::line_diff("a\nb\n", "a\nb\n").empty());
  CHECK(base::line_diff("a\nb\n", "a\nb").empty());
  CHECK(base::line_diff("", "a\nb\n") == "@@ -0,0 +1,2 @@\n+a\n+b\n");
  CHECK(base::line_diff("a\nb\n", "") == "@@ -1,2 +0,0 @@\n-a\n-b\n");
}

TEST_CASE("line diff: changes near each other stand together, far ones apart") {
  std::string before, near, far;
  for (int i = 1; i <= 30; ++i) {
    const auto line = std::to_string(i) + "\n";
    before += line;
    near += i == 10 || i == 17 ? "new\n" : line;
    far += i == 10 || i == 18 ? "new\n" : line;
  }
  const auto stretches = [](const std::string& diff) { return base::split(diff, '@').size() / 2; };
  CHECK(stretches(base::line_diff(before, near)) == 1);
  CHECK(stretches(base::line_diff(before, far)) == 2);
}

TEST_CASE("line diff: applied to the old text it gives the new one, whatever changed") {
  std::mt19937 rnd(7);
  const auto some = [&](int most) { return static_cast<int>(rnd() % static_cast<unsigned>(most + 1)); };
  for (int round = 0; round < 3000; ++round) {
    std::vector<std::string> lines;
    for (int n = some(40); n > 0; --n) lines.emplace_back(1, static_cast<char>('a' + some(round % 3 == 0 ? 2 : 20)));  // often the same line twice
    auto now = lines;
    for (int n = some(6); n > 0; --n) {
      const auto at = static_cast<std::ptrdiff_t>(some(static_cast<int>(now.size())));
      if (some(1) == 0 || at == static_cast<std::ptrdiff_t>(now.size())) now.insert(now.begin() + at, std::string(1, static_cast<char>('a' + some(20))));
      else now.erase(now.begin() + at);
    }
    const auto text = [](const std::vector<std::string>& l) { return l.empty() ? std::string() : base::join(l, "\n") + "\n"; };
    const auto before = text(lines), after = text(now);
    const auto context = static_cast<std::size_t>(some(4));
    const auto diff = base::line_diff(before, after, context);
    REQUIRE_MESSAGE(patched(before, diff) == after, before, "-> ", after, "by\n", diff);
    REQUIRE(diff.empty() == (before == after));
  }
}

TEST_CASE("line diff: two long texts that share nothing are not compared for minutes") {
  std::string before, after;
  for (int i = 0; i < 40000; ++i) {
    before += "old " + std::to_string(i) + "\n";
    after += "new " + std::to_string(i) + "\n";
  }
  const auto began = std::chrono::steady_clock::now();
  const auto diff = base::line_diff("same\n" + before, "same\n" + after);
  CHECK(std::chrono::steady_clock::now() - began < std::chrono::seconds(5));
  CHECK(diff.starts_with("@@ -1,40001 +1,40001 @@\n same\n-old 0\n"));
  CHECK(diff.ends_with("+new 39999\n"));
}
