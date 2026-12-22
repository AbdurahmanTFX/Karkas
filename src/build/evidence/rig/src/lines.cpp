#include "lines.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMostReport = std::size_t{512} << 20;
constexpr std::size_t kAtOnce = 100;  // files of counters in one command

std::string_view next_line(std::string_view& text) {
  const auto end = text.find('\n');
  auto line = text.substr(0, end);
  text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
  if (line.ends_with('\r')) line.remove_suffix(1);
  return line;
}

std::optional<int> number(std::string_view s) {
  int n = 0;
  s = base::trim(s);
  const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n);
  return error == std::errc() && end != s.data() ? std::optional(n) : std::nullopt;
}

// The name of a source file from the root of the tree; "" when it is no file of it. A relative name is as the compiler was
// given it: from the tree or from a folder above the object file.
std::string in_tree(std::string_view name, const fs::path& tree, const fs::path& object = {}) {
  const auto file = fs::path(std::string(name));
  auto inside = [&](const fs::path& p) -> std::string {
    const auto rel = p.lexically_normal().lexically_relative(tree.lexically_normal());
    const auto text = rel.generic_string();
    return text.empty() || text == "." || text.starts_with("..") ? std::string() : text;
  };
  if (file.is_absolute()) return inside(file);
  std::error_code ec;
  for (auto dir = object; !dir.empty() && !inside(dir).empty(); dir = dir.parent_path()) {
    if (const auto p = dir / file; fs::is_regular_file(p, ec)) return inside(p);
  }
  return inside(tree / file);
}

RanLines sorted(const std::map<std::string, std::set<int>>& ran) {
  RanLines out;
  for (const auto& [file, lines] : ran) {
    if (!lines.empty()) out[file].assign(lines.begin(), lines.end());
  }
  return out;
}

void add_gcov(std::string_view report, const fs::path& tree, const fs::path& counts, std::map<std::string, std::set<int>>& ran) {
  std::string source, file;
  while (!report.empty()) {
    const auto line = next_line(report);
    const auto first = line.find(':');
    const auto second = first == std::string_view::npos ? first : line.find(':', first + 1);
    if (second == std::string_view::npos) continue;
    const auto count = base::trim(line.substr(0, first));
    const auto at = number(line.substr(first + 1, second - first - 1));
    if (!at) continue;
    if (*at == 0) {
      const auto rest = line.substr(second + 1);
      if (rest.starts_with("Source:")) {
        source = rest.substr(7);
        file = in_tree(source, tree);
      } else if (rest.starts_with("Graph:") && !counts.empty() && !fs::path(source).is_absolute()) {
        const auto rel = (counts / fs::path(std::string(rest.substr(6)))).lexically_normal().lexically_relative(counts.lexically_normal());
        file = in_tree(source, tree, (tree.root_path() / rel).parent_path());
      }
      continue;
    }
    // "3", "3*" (a part of the line did not run); "-" is no code, "#####" and "=====" did not run
    if (!file.empty() && !count.empty() && count[0] >= '1' && count[0] <= '9') ran[file].insert(*at);
  }
}

// The gcov of the compiler that built it.
std::vector<std::string> gcov_of(const fs::path& build) {
  std::string compiler;
  if (const auto cache = base::read_file(build / "CMakeCache.txt")) {
    for (std::string_view text = *cache; !text.empty();) {
      const auto line = next_line(text);
      if (line.starts_with("CMAKE_CXX_COMPILER:") || (compiler.empty() && line.starts_with("CMAKE_C_COMPILER:"))) compiler = line.substr(line.find('=') + 1);
    }
  }
  const auto name = fs::path(compiler).filename().string();
  if (base::contains(name, "clang")) return {"llvm-cov", "gcov"};
  const auto dash = name.rfind("++-") != std::string::npos ? name.rfind("++-") + 2 : name.rfind("cc-") != std::string::npos ? name.rfind("cc-") + 2 : std::string::npos;
  return {dash == std::string::npos ? "gcov" : "gcov" + name.substr(dash)};  // g++-14: gcov-14
}

std::uint32_t word(std::string_view s, std::size_t at) {
  std::uint32_t w = 0;
  for (std::size_t i = 0; i < 4; ++i) w |= static_cast<std::uint32_t>(static_cast<unsigned char>(s[at + i])) << (8 * i);
  return w;
}

}  // namespace

bool nothing_ran(std::string_view s) {
  constexpr std::uint32_t kMagic = 0x67636461, kCounters = 0x01a10000, kLastCounters = 0x01ff0000;
  if (s.size() < 16 || word(s, 0) != kMagic) return false;
  // "B62*": GCC 16. Since GCC 12 a length counts bytes and is negative where every counter is zero.
  if (!(s[7] > 'B' || (s[7] == 'B' && s[6] >= '2')) || s[7] > 'Z') return false;
  for (std::size_t at = 16; at < s.size();) {
    if (at + 8 > s.size()) return at + 4 == s.size() && word(s, at) == 0;  // the end
    const auto tag = word(s, at);
    const auto length = static_cast<std::int32_t>(word(s, at + 4));
    at += 8;
    if (length < 0) continue;
    if (at + static_cast<std::size_t>(length) > s.size()) return false;
    if (tag >= kCounters && tag <= kLastCounters && s.substr(at, static_cast<std::size_t>(length)).find_first_not_of('\0') != std::string_view::npos) return false;
    at += static_cast<std::size_t>(length);
  }
  return true;
}

RanLines read_gcov(std::string_view report, const fs::path& tree) {
  std::map<std::string, std::set<int>> ran;
  add_gcov(report, tree, {}, ran);
  return sorted(ran);
}

RanLines read_lcov(std::string_view report, const fs::path& tree) {
  std::map<std::string, std::set<int>> ran;
  std::string file;
  while (!report.empty()) {
    const auto line = next_line(report);
    if (line.starts_with("SF:")) {
      file = in_tree(line.substr(3), tree);
    } else if (line.starts_with("DA:") && !file.empty()) {
      const auto rest = line.substr(3);
      const auto comma = rest.find(',');
      const auto at = number(rest.substr(0, comma));
      const auto count = comma == std::string_view::npos ? std::string_view() : base::trim(rest.substr(comma + 1));
      if (at && !count.empty() && count[0] >= '1' && count[0] <= '9') ran[file].insert(*at);
    }
  }
  return sorted(ran);
}

Result<RanLines> lines_of_run(const fs::path& counts, const fs::path& tree, const fs::path& build) {
  std::error_code ec;
  std::vector<std::string> files;
  for (const auto& e : fs::recursive_directory_iterator(counts, ec)) {
    if (e.path().extension() != ".gcda") continue;
    const auto text = base::read_file(e.path());
    if (!text || nothing_ran(*text)) continue;
    // The notes of the compiler lie beside the object file, the counters under the same path in `counts`.
    auto notes = e.path();
    notes.replace_extension(".gcno");
    const auto original = build.root_path() / notes.lexically_relative(counts);
    if (!fs::is_regular_file(original, ec)) continue;
    fs::create_symlink(original, notes, ec);
    if (ec) fs::copy_file(original, notes, fs::copy_options::overwrite_existing, ec);
    if (!ec) files.push_back(e.path().string());
  }
  std::ranges::sort(files);
  std::map<std::string, std::set<int>> ran;
  const auto tool = gcov_of(build);
  for (std::size_t i = 0; i < files.size(); i += kAtOnce) {
    base::RunOptions o;
    o.argv = tool;
    o.argv.insert(o.argv.end(), {"-t", "-r", "-s", tree.string()});
    o.argv.insert(o.argv.end(), files.begin() + static_cast<std::ptrdiff_t>(i), files.begin() + static_cast<std::ptrdiff_t>(std::min(i + kAtOnce, files.size())));
    o.cwd = counts;
    o.max_output = kMostReport;
    const auto r = base::run(o);
    if (!r) return std::unexpected(r.error());
    if (!r->ok()) return fail("evidence", tool[0] + ": " + base::truncate_utf8(base::trim(r->output), 300));
    add_gcov(r->output, tree, counts, ran);
  }
  return sorted(ran);
}

}  // namespace kk::build
