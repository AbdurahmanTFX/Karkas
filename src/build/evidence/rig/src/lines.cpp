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
#include <utility>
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

// The folders of the object files by the names of their notes in the folder the counters were written to.
using Beside = std::map<fs::path, fs::path>;

// A file below `above` by a name that may have some folders too many in front.
fs::path below(const fs::path& above, const fs::path& name) {
  std::error_code ec;
  for (auto from = name.begin(); from != name.end(); ++from) {
    auto p = above;
    for (auto part = from; part != name.end(); ++part) p /= *part;
    if (fs::is_regular_file(p, ec)) return p;
  }
  return {};
}

void add_gcov(std::string_view report, const fs::path& tree, const fs::path& counts, const Beside& beside, std::map<std::string, std::set<int>>& ran) {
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
        if (const auto it = beside.find(rel); it != beside.end()) file = in_tree(source, tree, it->second);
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
  add_gcov(report, tree, {}, {}, ran);
  return sorted(ran);
}

RanLines read_lcov(std::string_view report, const fs::path& tree) {
  std::map<std::string, std::set<int>> ran;
  // One record: a file with its lines and its functions.
  std::string file;
  std::set<int> lines;
  std::vector<std::pair<int, std::string>> begins;  // the first line of a function
  std::map<std::string, std::vector<bool>> called;  // by name, in the order of the functions
  auto keep = [&] {
    // The line a function begins at also runs when its file is loaded and the function is only made known.
    std::set<int> never, some;
    std::map<std::string, std::size_t> nth;
    for (const auto& [at, name] : begins) {
      const auto& of = called[name];
      if (const auto n = nth[name]++; n < of.size()) (of[n] ? some : never).insert(at);
    }
    std::erase_if(lines, [&](int n) { return never.contains(n) && !some.contains(n); });
    if (!file.empty()) ran[file].insert(lines.begin(), lines.end());
    file.clear();
    lines.clear();
    begins.clear();
    called.clear();
  };
  while (!report.empty()) {
    const auto line = next_line(report);
    const auto rest = line.substr(line.find(':') + 1);
    const auto comma = rest.find(',');
    if (line.starts_with("SF:")) {
      keep();
      file = in_tree(rest, tree);
    } else if (line == "end_of_record") {
      keep();
    } else if (comma == std::string_view::npos) {
      continue;
    } else if (line.starts_with("FN:")) {  // <first line>,[<last line>,]<name>
      auto name = rest.substr(comma + 1);
      if (const auto last = name.find(','); last != std::string_view::npos && last > 0 && name.substr(0, last).find_first_not_of("0123456789") == std::string_view::npos) name.remove_prefix(last + 1);
      if (const auto at = number(rest.substr(0, comma))) begins.emplace_back(*at, std::string(name));
    } else if (line.starts_with("FNDA:")) {  // <count>,<name>
      called[std::string(rest.substr(comma + 1))].push_back(number(rest.substr(0, comma)).value_or(0) > 0);
    } else if (line.starts_with("DA:")) {
      const auto at = number(rest.substr(0, comma));
      const auto count = base::trim(rest.substr(comma + 1));
      if (at && !count.empty() && count[0] >= '1' && count[0] <= '9') lines.insert(*at);
    }
  }
  keep();
  return sorted(ran);
}

Result<RanLines> lines_of_run(const fs::path& counts, const fs::path& above, const fs::path& tree, const fs::path& build) {
  std::error_code ec;
  std::vector<std::string> files;
  Beside beside;
  for (fs::recursive_directory_iterator it(counts, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    const auto& e = *it;
    if (e.path().extension() != ".gcda") continue;
    const auto text = base::read_file(e.path());
    if (!text || nothing_ran(*text)) continue;
    // The notes of the compiler lie beside the object file, the counters under the same path in `counts`.
    auto notes = e.path();
    notes.replace_extension(".gcno");
    const auto name = notes.lexically_relative(counts);
    const auto original = below(above, name);
    if (original.empty()) continue;
    beside.emplace(name, original.parent_path());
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
    o.argv.insert(o.argv.end(), {"-t", "-r", "-s", tree.generic_string()});  // gcov compares letter by letter, and CMake writes / on Windows too
    o.argv.insert(o.argv.end(), files.begin() + static_cast<std::ptrdiff_t>(i), files.begin() + static_cast<std::ptrdiff_t>(std::min(i + kAtOnce, files.size())));
    o.cwd = counts;
    o.max_output = kMostReport;
    const auto r = base::run(o);
    if (!r) return std::unexpected(r.error());
    if (!r->ok()) return fail("evidence", tool[0] + ": " + base::truncate_utf8(base::trim(r->output), 300));
    add_gcov(r->output, tree, counts, beside, ran);
  }
  return sorted(ran);
}

}  // namespace kk::build
