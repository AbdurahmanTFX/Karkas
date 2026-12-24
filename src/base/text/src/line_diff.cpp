#include "kk/base/line_diff.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fmt/format.h>
#include <string>
#include <string_view>
#include <vector>

namespace kk::base {

namespace {

// Longer stretches than this (their lengths multiplied) are not compared line by line: the old one goes, the new one comes.
constexpr std::size_t kMostCells = 16U * 1024 * 1024;

std::vector<std::string_view> lines_of(std::string_view s) {
  std::vector<std::string_view> out;
  while (!s.empty()) {
    const auto end = s.find('\n');
    out.push_back(s.substr(0, end));
    if (end == std::string_view::npos) break;
    s.remove_prefix(end + 1);
  }
  return out;
}

// One line of the comparison, and how many lines of either text came before it.
struct Row {
  char op;  // ' ' | '-' | '+'
  std::size_t before, after;
};

std::vector<Row> compare(const std::vector<std::string_view>& a, const std::vector<std::string_view>& b) {
  const std::size_t shorter = std::min(a.size(), b.size());
  std::size_t head = 0;
  while (head < shorter && a[head] == b[head]) ++head;
  std::size_t tail = 0;
  while (tail < shorter - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) ++tail;
  const std::size_t n = a.size() - head - tail, m = b.size() - head - tail;  // what differs lies between them
  std::vector<Row> rows;
  rows.reserve(a.size() + m);
  for (std::size_t k = 0; k < head; ++k) rows.push_back({' ', k, k});
  std::size_t i = 0, j = 0;
  if (n != 0 && m != 0 && n <= kMostCells / m) {
    // same[i, j]: how many lines the rests of both have in common. It fits: the shorter one has at most 4096 lines.
    std::vector<std::uint16_t> same((n + 1) * (m + 1), 0);
    const auto at = [&](std::size_t x, std::size_t y) -> std::uint16_t& { return same[(x * (m + 1)) + y]; };
    for (std::size_t x = n; x-- > 0;) {
      for (std::size_t y = m; y-- > 0;) {
        at(x, y) = a[head + x] == b[head + y] ? static_cast<std::uint16_t>(at(x + 1, y + 1) + 1) : std::max(at(x + 1, y), at(x, y + 1));
      }
    }
    while (i < n && j < m) {
      if (a[head + i] == b[head + j]) {
        rows.push_back({' ', head + i, head + j});
        ++i, ++j;
      } else if (at(i + 1, j) >= at(i, j + 1)) {
        rows.push_back({'-', head + i, head + j});
        ++i;
      } else {
        rows.push_back({'+', head + i, head + j});
        ++j;
      }
    }
  }
  for (; i < n; ++i) rows.push_back({'-', head + i, head + j});
  for (; j < m; ++j) rows.push_back({'+', head + i, head + j});
  for (std::size_t k = 0; k < tail; ++k) rows.push_back({' ', head + n + k, head + m + k});
  return rows;
}

// "3,4": the first line of a stretch and how many it has; an empty one names the line before it.
std::string place(std::size_t lines_before, std::size_t count) { return fmt::format("{},{}", count == 0 ? lines_before : lines_before + 1, count); }

}  // namespace

std::string line_diff(std::string_view before, std::string_view after, std::size_t context) {
  const auto a = lines_of(before), b = lines_of(after);
  const auto rows = compare(a, b);
  std::string out;
  for (std::size_t next = 0; next < rows.size();) {
    const auto changed = [&](std::size_t from) {
      while (from < rows.size() && rows[from].op == ' ') ++from;
      return from;
    };
    const auto first = changed(next);
    if (first == rows.size()) break;
    const auto from = first - std::min(first - next, context);
    std::size_t end = first + 1;  // behind the last changed line of this stretch; a gap that its context would fill is part of it
    for (auto more = changed(end); more < rows.size() && more - end <= 2 * context; more = changed(end)) end = more + 1;
    const auto to = std::min(rows.size(), end + context);
    std::size_t went = 0, came = 0;
    std::string text;
    for (auto r = from; r < to; ++r) {
      const auto& row = rows[r];
      went += row.op != '+' ? 1 : 0;
      came += row.op != '-' ? 1 : 0;
      text += row.op;
      text += row.op == '+' ? b[row.after] : a[row.before];
      text += '\n';
    }
    out += fmt::format("@@ -{} +{} @@\n", place(rows[from].before, went), place(rows[from].after, came)) + text;
    next = to;
  }
  return out;
}

}  // namespace kk::base
