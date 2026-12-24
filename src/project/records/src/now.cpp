#include "kk/project/now.hpp"

#include <algorithm>
#include <charconv>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::project {

namespace fs = std::filesystem;

namespace {

// One line of text: every run of white space is one space, cut at kNowLineBytes.
std::string one_line(std::string_view text) {
  auto line = base::join(base::split_ws(text), " ");
  if (line.size() <= kNowLineBytes) return line;
  return base::truncate_utf8(line, kNowLineBytes - 3) + "...";
}

// Adds `text` as the newest line; the same line from before goes, and so do the oldest over `keep`.
bool add_line(std::vector<std::string>& lines, const std::string& text, std::size_t keep) {
  auto line = one_line(text);
  if (line.empty()) return false;
  std::erase(lines, line);
  lines.push_back(std::move(line));
  if (lines.size() > keep) lines.erase(lines.begin(), lines.end() - static_cast<std::ptrdiff_t>(keep));
  return true;
}

}  // namespace

fs::path now_file(const fs::path& root) { return root / ".karkas" / "now.ksl"; }

Result<NowNotes> load_now(const fs::path& root) {
  NowNotes n;
  std::error_code ec;
  if (!fs::exists(now_file(root), ec)) return n;
  auto text = base::read_file(now_file(root));
  if (!text) return std::unexpected(text.error());
  for (const auto& raw : base::split(*text, '\n')) {
    auto line = base::trim(raw);
    auto gap = line.find_first_of(" \t");
    if (gap == std::string_view::npos) continue;
    const auto key = line.substr(0, gap);
    const std::string value(base::trim(line.substr(gap)));
    if (key == "decided") {
      n.decided.push_back(value);
    } else if (key == "tried") {
      n.tried.push_back(value);
    } else if (key == "done") {
      n.done.push_back(value);
    } else if (key == "next") {
      n.next = value;
    } else if (key == "since") {
      std::from_chars(value.data(), value.data() + value.size(), n.since);
    }
  }
  return n;
}

Result<void> note_now(const fs::path& root, const NowNotes& add) {
  auto was = load_now(root);
  if (!was) return std::unexpected(was.error());
  auto& n = *was;
  bool any = false;
  bool finished = false;
  for (const auto& t : add.done) finished = add_line(n.done, t, kNowKeepDone) || finished;
  if (finished) {
    n.tried.clear();
    n.next.clear();
  }
  for (const auto& t : add.decided) any = add_line(n.decided, t, kNowKeep) || any;
  for (const auto& t : add.tried) any = add_line(n.tried, t, kNowKeep) || any;
  if (auto next = one_line(add.next); !next.empty()) {
    n.next = std::move(next);
    any = true;
  }
  if (!any && !finished) return fail("now", "nothing to note: give decided, tried, next or done");
  if (finished || n.since == 0) n.since = base::unix_now();

  std::string out = "@now\nsince   " + std::to_string(n.since) + "\n";
  for (const auto& t : n.decided) out += "decided " + t + "\n";
  for (const auto& t : n.tried) out += "tried   " + t + "\n";
  for (const auto& t : n.done) out += "done    " + t + "\n";
  if (!n.next.empty()) out += "next    " + n.next + "\n";
  std::error_code ec;
  fs::create_directories(now_file(root).parent_path(), ec);
  return base::write_file(now_file(root), out);
}

}  // namespace kk::project
