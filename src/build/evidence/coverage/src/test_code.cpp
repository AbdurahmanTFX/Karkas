// What of its files a test is: the functions and cases it runs. No language is parsed: a piece goes from a line that stands
// furthest to the left to the next such one.
#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/coverage.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

constexpr int kLong = 80;  // lines; of a longer piece only the inner ones that ran are shown, with its first line

class Pieces {
 public:
  Pieces(std::vector<std::string> lines, const TestFile& file, std::string_view test) : lines_(std::move(lines)), file_(file) {
    const auto at = test.rfind(": ");
    name_ = at == std::string_view::npos ? test : test.substr(at + 2);
  }

  std::vector<TestCode> chosen() {
    if (file_.lines.empty()) add(1, static_cast<int>(lines_.size()));
    else cut(1, static_cast<int>(lines_.size()));
    return std::move(out_);
  }

 private:
  [[nodiscard]] const std::string& line(int n) const { return lines_[static_cast<std::size_t>(n - 1)]; }
  [[nodiscard]] bool blank(int n) const { return base::trim(line(n)).empty(); }
  [[nodiscard]] std::size_t indent(int n) const { return line(n).find_first_not_of(" \t"); }
  // A bracket or a word that only ends what began before.
  [[nodiscard]] bool closes(int n) const {
    const auto s = base::trim(line(n));
    return s.starts_with("}") || s.starts_with(")") || s.starts_with("]") || s.starts_with("{") || s == "end" || s == "fi" || s == "done";
  }
  [[nodiscard]] bool ran(int from, int to) const {
    return std::ranges::any_of(file_.lines, [&](int n) { return n >= from && n <= to; });
  }

  void add(int from, int to) {
    while (to > from && blank(to)) --to;
    TestCode c{file_.path, from, to, {}};
    for (int n = from; n <= to; ++n) c.text += fmt::format("{} {}\n", n, line(n));
    if (from <= to) out_.push_back(std::move(c));
  }

  // The first line of a case or a method also runs when it is only made known, before any test.
  [[nodiscard]] bool is_run(int from, int to) const {
    if (ran(from + 1, to)) return true;
    return !name_.empty() && ran(from, from) && base::contains(line(from), name_);
  }

  void cut(int from, int to) {
    std::size_t left = std::string::npos;
    for (int n = from; n <= to; ++n) {
      if (!blank(n)) left = std::min(left, indent(n));
    }
    std::vector<int> starts;
    for (int n = from; n <= to; ++n) {
      if (!blank(n) && indent(n) == left && (starts.empty() || !closes(n))) starts.push_back(n);
    }
    for (std::size_t i = 0; i < starts.size(); ++i) {
      const int first = starts[i], last = i + 1 < starts.size() ? starts[i + 1] - 1 : to;
      if (!is_run(first, last)) continue;
      if (last - first < kLong) {
        add(first, last);
      } else {
        add(first, first);
        cut(first + 1, last);
      }
    }
  }

  std::vector<std::string> lines_;
  const TestFile& file_;
  std::string_view name_;
  std::vector<TestCode> out_;
};

std::vector<std::string> lines_of(std::string_view text) {
  std::vector<std::string> out;
  while (!text.empty()) {
    const auto end = std::min(text.find('\n'), text.size());
    out.emplace_back(text.substr(0, end));
    text.remove_prefix(std::min(end + 1, text.size()));
  }
  return out;
}

}  // namespace

std::vector<TestCode> code_of(const TestFacts& test, const fs::path& root) {
  std::vector<TestCode> out;
  for (const auto& f : test.files) {
    const auto text = base::read_file(root / f.path);
    if (!text || text->empty()) continue;
    for (auto& c : Pieces(lines_of(*text), f, test.name).chosen()) out.push_back(std::move(c));
  }
  return out;
}

}  // namespace kk::build
