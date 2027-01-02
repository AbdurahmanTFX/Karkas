#include "kk/agents/leaf_tools.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fmt/format.h>
#include <iterator>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/agents/sandbox.hpp"
#include "kk/agents/types.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/header_contract.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/piece.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "tool_answers.hpp"

namespace kk::agents {

namespace fs = std::filesystem;

namespace {

// "no such file: x; impl/ has: a.cpp, b.cpp" — what is there instead, so the agent does not guess.
std::string missing(const Sandbox& sb, const fs::path& abs, const char* what, const std::string& asked) {
  std::string out = fmt::format("no such {}: {}", what, asked);
  std::error_code ec;
  for (auto dir = abs.parent_path(); !dir.empty() && dir != dir.parent_path(); dir = dir.parent_path()) {
    if (!sb.resolve_read(sb.display(dir)).has_value()) break;  // left the sandbox
    if (!fs::is_directory(dir, ec)) continue;
    std::vector<std::string> names;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      auto n = e.path().filename().string();
      if (n.starts_with(".")) continue;
      names.push_back(e.is_directory(ec) ? n + "/" : n);
    }
    std::sort(names.begin(), names.end());
    if (names.size() > 30) {
      auto more = names.size() - 30;
      names.resize(30);
      names.push_back(fmt::format("and {} more", more));
    }
    auto where = sb.display(dir);
    out += fmt::format("; {} has: {}", where == "." ? std::string("your folder") : where,
                       names.empty() ? std::string("nothing yet") : base::join(names, ", "));
    break;
  }
  return out;
}

// Why the pattern is refused before std::regex sees it ("" = fine): nested repetition and backreferences can take
// minutes on one line.
std::string unsafe_regex(std::string_view p) {
  struct Group {
    bool has_quant = false;
    bool has_alt = false;
  };
  std::vector<Group> stack;
  bool in_class = false;
  std::size_t class_start = 0;
  int quant_count = 0;
  for (std::size_t i = 0; i < p.size(); ++i) {
    char ch = p[i];
    if (in_class) {
      if (ch == '\\' && i + 1 < p.size()) {
        ++i;
        continue;
      }
      if (ch == ']' && !(i == class_start || (i == class_start + 1 && p[class_start] == '^'))) {
        in_class = false;
      }
      continue;
    }
    if (ch == '\\') {
      if (i + 1 < p.size() && p[i + 1] >= '1' && p[i + 1] <= '9') {
        return "backreferences are not allowed in grep (catastrophic backtracking risk)";
      }
      if (i + 1 < p.size()) ++i;
      continue;
    }
    if (ch == '[') {
      in_class = true;
      class_start = i + 1;
      continue;
    }
    if (ch == '(') {
      if (stack.size() >= 6) return "regex group nesting exceeds limit (6)";
      stack.push_back({});
      continue;
    }
    if (ch == '|') {
      if (!stack.empty()) stack.back().has_alt = true;
      continue;
    }
    if (ch == ')') {
      if (stack.empty()) break;
      Group g = stack.back();
      stack.pop_back();
      char next = (i + 1 < p.size()) ? p[i + 1] : '\0';
      if ((next == '*' || next == '+' || next == '{') && (g.has_quant || g.has_alt)) {
        return "nested quantifiers or repeated alternation are refused (ReDoS risk); simplify the pattern";
      }
      if (!stack.empty() && (g.has_quant || next == '*' || next == '+' || next == '?' || next == '{')) {
        stack.back().has_quant = true;
      }
      continue;
    }
    if (ch == '*' || ch == '+' || ch == '?' || ch == '{') {
      if (ch == '{') {
        auto close = p.find('}', i + 1);
        if (close != std::string_view::npos) {
          int cur_num = 0;
          for (std::size_t k = i + 1; k < close; ++k) {
            if (p[k] >= '0' && p[k] <= '9') {
              cur_num = cur_num * 10 + (p[k] - '0');
              if (cur_num > 256) return "regex quantifier bound exceeds 256";
            } else {
              cur_num = 0;
            }
          }
          i = close;
        }
      }
      if (i + 1 < p.size() && p[i + 1] == '?') ++i;  // non-greedy suffix
      if (++quant_count > 16) return "too many quantifiers in regex (limit 16)";
      if (!stack.empty()) stack.back().has_quant = true;
    }
  }
  return {};
}

constexpr std::size_t kMuchCode = 60;  // lines: less than this may go without a word

// The lines of a code file that say something, trimmed: no brackets alone, no comments, no includes.
std::vector<std::string> telling_lines(const std::string& text) {
  std::vector<std::string> out;
  for (const auto& line : base::split(text, '\n', false)) {
    const auto t = base::trim(line);
    if (t.size() < 8 || t.starts_with("//") || t.starts_with("*") || t.starts_with("/*") || t.starts_with("#")) continue;
    out.emplace_back(t);
  }
  return out;
}

// The types and functions these lines define, the first ones: "PlayingScene, FishingScene, load_level and 12 more".
std::string defined_in(const std::vector<std::string>& lines) {
  static const std::regex type(R"(^(?:export\s+|pub\s+|final\s+|abstract\s+)*(?:class|struct|def|function|func|fn|trait|interface)\s+([A-Za-z_]\w*))");
  static const std::regex method(R"(\b([A-Za-z_]\w*::~?[A-Za-z_]\w*)\s*\([^;]*$)");
  std::vector<std::string> types, methods;
  for (const auto& l : lines) {
    if (l.size() > 400) continue;
    std::smatch m;
    auto& to = std::regex_search(l, m, type) ? types : methods;
    if (m.empty() && !std::regex_search(l, m, method)) continue;
    if (std::string name = m[1]; !l.ends_with(";") && std::ranges::find(to, name) == to.end()) to.push_back(std::move(name));
  }
  types.insert(types.end(), methods.begin(), methods.end());
  constexpr std::size_t kNamed = 12;
  const auto more = types.size() > kNamed ? types.size() - kNamed : 0;
  if (more > 0) types.resize(kNamed);
  return base::join(types, ", ") + (more > 0 ? fmt::format(" and {} more", more) : "");
}

}  // namespace

ToolOutcome LeafToolHost::read_file(const nlohmann::json& in) {
  auto p = sb_.resolve_read(base::json_text(in, "path"));
  if (!p) return err(p.error().message);
  std::error_code ec;
  if (fs::is_directory(*p, ec)) return err("this is a folder; use list_dir");
  if (!fs::exists(*p, ec)) return err(missing(sb_, *p, "file", base::json_text(in, "path")));
  auto text = base::read_file(*p);
  if (!text) return err("cannot read " + base::json_text(in, "path"));
  reads_.push_back(sb_.display(*p));
  if (const auto name = base::json_text(in, "name"); !name.empty()) {
    std::string out;
    for (const auto& x : project::pieces_of(*text, *p, name)) out += fmt::format("lines {}-{}\n", x.from, x.to) + x.text;
    if (out.empty()) return err(fmt::format("no definition of {} in {}: grep finds where it is", name, base::json_text(in, "path")));
    return ok(out);
  }
  int offset = in.value("offset", 0);
  int limit = in.value("limit", 0);
  if (offset > 0 || limit > 0) {
    // Raw lines: base::split trims, and a model copies these lines into edit_file's `old`, which
    // must match the file with its indentation (flappy T-0014: a tester got its code unindented).
    std::vector<std::string> lines;
    for (std::size_t start = 0; start <= text->size();) {
      auto end = text->find('\n', start);
      if (end == std::string::npos) end = text->size();
      lines.push_back(text->substr(start, end - start));
      start = end + 1;
    }
    std::string out;
    int from_line = std::max(1, offset);
    int to_line = limit > 0 ? from_line + limit - 1 : static_cast<int>(lines.size());
    for (int i = from_line; i <= to_line && i <= static_cast<int>(lines.size()); ++i) out += lines[static_cast<std::size_t>(i - 1)] + "\n";
    return ok(out);
  }
  constexpr std::size_t kMax = 64 * 1024;
  if (text->size() > kMax) return ok(base::truncate_utf8(*text, kMax) + "\n... (truncated; use offset/limit)");
  return ok(*text);
}

ToolOutcome LeafToolHost::list_dir(const nlohmann::json& in) const {
  std::string path = base::json_text(in, "path");
  auto p = sb_.resolve_read(path.empty() ? "." : path);
  if (!p) return err(p.error().message);
  std::error_code ec;
  if (!fs::exists(*p, ec)) {
    // The own folder of an integration tester exists only after its first file.
    if (sb_.display(*p) == ".") return ok("(empty: nothing is written here yet)\n");
    return err(missing(sb_, *p, "folder", path));
  }
  if (!fs::is_directory(*p, ec)) return err(fmt::format("{} is a file, not a folder: use read_file", path));
  std::vector<std::string> entries;
  std::size_t hidden = 0;
  for (const auto& e : fs::directory_iterator(*p, ec)) {
    auto n = e.path().filename().string();
    if (n.starts_with(".")) continue;
    // Only what can be read is listed (an imported block's folder holds other blocks' files too).
    if (!sb_.resolve_read(sb_.display(e.path())).has_value()) {
      ++hidden;
      continue;
    }
    if (e.is_directory(ec)) {
      entries.push_back(n + "/");
    } else {
      entries.push_back(fmt::format("{} {}", n, e.file_size(ec)));
    }
  }
  std::sort(entries.begin(), entries.end());
  std::string out = entries.empty() ? "(empty)\n" : base::join(entries, "\n") + "\n";
  if (hidden > 0 && sb_.imported()) out += fmt::format("({} more entries belong to other blocks or are not readable)\n", hidden);
  return ok(out);
}

ToolOutcome LeafToolHost::grep(const nlohmann::json& in) {
  constexpr std::size_t kMaxPatternBytes = 512;
  constexpr std::size_t kMaxRegexLineBytes = 4096;
  const std::string pat = base::json_text(in, "pattern");
  if (pat.size() > kMaxPatternBytes) return err("bad regex: pattern is too long (limit 512 bytes)");
  const bool literal = pat.find_first_of(".^$*+?()[]{}|\\") == std::string::npos;
  std::regex re;
  if (!literal) {
    if (auto unsafe = unsafe_regex(pat); !unsafe.empty()) return err("bad regex: " + unsafe);
    try {
      re = std::regex(pat);
    } catch (const std::regex_error& e) {
      return err(std::string("bad regex: ") + e.what());
    }
  }
  std::string path = base::json_text(in, "path");
  auto p = sb_.resolve_read(path.empty() ? "." : path);
  if (!p) return err(p.error().message);
  std::vector<std::string> hits;
  std::error_code ec;
  auto scan = [&](const fs::path& f) {
    if (!sb_.resolve_read(sb_.display(f))) return;
    std::error_code size_ec;
    if (fs::file_size(f, size_ec) > (4u << 20)) return;
    auto text = base::read_file(f);
    if (!text) return;
    if (text->find('\0') < 1024) return;  // binary (images, sounds)
    int n = 0;
    for (const auto& line : base::split(*text, '\n', false)) {
      ++n;
      if (hits.size() >= 100) return;
      bool matched = false;
      if (literal) {
        matched = line.find(pat) != std::string::npos;
      } else if (line.size() <= kMaxRegexLineBytes) {
        matched = std::regex_search(line, re);
      } else {
        auto slice = base::truncate_utf8(line, kMaxRegexLineBytes);
        matched = std::regex_search(slice, re);
      }
      if (matched) hits.push_back(fmt::format("{}:{}: {}", sb_.display(f), n, base::truncate_utf8(base::trim(line), 512)));
    }
    reads_.push_back(sb_.display(f));
  };
  if (fs::is_regular_file(*p, ec)) {
    scan(*p);
  } else if (auto listed = sb_.search_files(*p); !listed.empty()) {
    // An imported block from the project root: its files and the headers it may read.
    for (const auto& f : listed) scan(f);
  } else {
    for (auto it = fs::recursive_directory_iterator(*p, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
      if (ec) break;
      if (it->is_directory(ec)) {
        // Folders the agent may not read are not walked (an imported project's build tree).
        if (!sb_.resolve_read(sb_.display(it->path())).has_value()) it.disable_recursion_pending();
        continue;
      }
      if (it->is_regular_file(ec)) scan(it->path());
    }
  }
  return ok(hits.empty() ? "(no matches)\n" : base::join(hits, "\n") + "\n");
}

std::string LeafToolHost::contract_broken(const fs::path& file, const std::string& content) const {
  if (sb_.api_access_of(file) == ApiAccess::ValuesOnly) {
    auto before = base::read_file(file).value_or("");
    if (!edit::api_values_or_new_constants(before, content)) {
      return sb_.dirs().api +
             "/ is the frozen contract: only values of its constants may change and new constexpr constants be "
                 "added (a removed or changed declaration, a new type, field or function is a contract change: "
                 "report needs_contract_change with a KSL proposal)";
    }
  } else if (sb_.api_access_of(file) == ApiAccess::Imported && !sb_.entry()) {
    // The public part of an imported header is what other blocks build on (ADR 0027); nothing builds
    // on the entry block, whose card may not list fn (E08): its public names are free (bugs.txt 28).
    std::string why;
    auto before = base::read_file(file);
    if (before && !edit::contract_kept(file, *before, content, &why)) {
      const bool header = project::language_of(file) != nullptr && project::language_of(file)->id == "cpp";
      return fmt::format("{}: {}. The public part of this {} is the contract of {}: {} may "
                             "change; a new or changed public function, type or field is a card change: report "
                             "needs_contract_change with the card line (e.g. '~ @block {}' then '+ fn reset() -> void')",
                             sb_.display(file), why, header ? "header" : "file", sb_.block(),
                             header ? "private members, inline bodies, initial values, comments, new #include lines and new public constants"
                                    : "private names, bodies, values, comments and imports",
                             sb_.block());
    }
  }
  return {};
}

LeafToolHost::Loss LeafToolHost::lost_code(const fs::path& file, const std::string& before, const std::string& after) const {
  const auto was = telling_lines(before);
  const auto is = telling_lines(after);
  if (was.size() < is.size() + kMuchCode) return {};  // written anew, not taken out
  std::set<std::string> there(is.begin(), is.end());
  std::vector<std::string> gone;
  std::ranges::copy_if(was, std::back_inserter(gone), [&](const std::string& l) { return !there.contains(l); });
  if (gone.size() < kMuchCode) return {};
  // Moved code is no loss: its lines are in another file by now.
  there.clear();
  const auto take = [&](const fs::path& f) {
    if (base::normalize(f) == base::normalize(file)) return;
    if (const auto text = base::read_file(f)) {
      auto lines = telling_lines(*text);
      there.insert(std::make_move_iterator(lines.begin()), std::make_move_iterator(lines.end()));
    }
  };
  if (const auto schema = project::load_schema(sb_.project())) {
    for (const auto& f : analysis::collect_code_files(*schema)) take(schema->root / f.path);
  }
  for (const auto& w : written_) {  // a new file may be on no card yet
    if (const auto p = sb_.resolve_read(w)) take(*p);
  }
  std::erase_if(gone, [&](const std::string& l) { return there.contains(l); });
  if (gone.size() < kMuchCode) return {};
  return {gone.size(), defined_in(gone)};
}

std::string LeafToolHost::keep_copy(const fs::path& file, const std::string& text) const {
  const auto folder = sb_.project() / ".karkas" / "cache" / "removed";
  const auto rel = base::rel_str(sb_.project(), file);
  std::error_code ec;
  for (int n = 1; n < 1000; ++n) {  // never over an older copy
    const auto copy = folder / fmt::format("{:03}", n) / rel;
    if (fs::exists(folder / fmt::format("{:03}", n), ec)) continue;
    return base::write_file(copy, text) ? base::rel_str(sb_.project(), copy) : std::string();
  }
  return {};
}

std::vector<std::string> LeafToolHost::removed() const {
  std::vector<std::string> out;
  for (const auto& [file, f] : found_) {
    if (f.loss.lines == 0) continue;
    out.push_back(fmt::format("{} lines of code went from {} and are in no other file{}; {}", f.loss.lines, file, f.loss.names.empty() ? "" : ": " + f.loss.names,
                              f.copy.empty() ? std::string("the file as it was could not be kept") : "the file as it was: " + f.copy));
  }
  return out;
}

ToolOutcome LeafToolHost::write_file(const nlohmann::json& in, bool edit) {
  auto p = sb_.resolve_write(base::json_text(in, "path"));
  if (!p) return err(p.error().message);
  std::string content;
  if (edit) {
    auto text = base::read_file(*p);
    if (!text) return err("cannot read " + base::json_text(in, "path"));
    std::string old = base::json_text(in, "old");
    if (old.empty()) return err("old must not be empty");
    std::size_t first = text->find(old);
    if (first == std::string::npos) return err("old text not found");
    if (text->find(old, first + 1) != std::string::npos) return err("old text is not unique; include more context");
    content = text->substr(0, first) + base::json_text(in, "new") + text->substr(first + old.size());
  } else {
    content = base::json_text(in, "content");
  }
  if (sb_.is_own_api(*p)) {
    if (auto why = contract_broken(*p, content); !why.empty()) return err(why);
    api_written_ = true;
  }
  // Code that goes and is nowhere else is lost for good where nobody keeps versions: said once before, and kept (bugs.txt 33: a worker
  // told to remove the duplicates of a split cut 800 lines whose new blocks were still empty shells). Counted from the file as this run
  // found it: many small edits come to the same.
  Shrunk* mine = nullptr;
  if (project::is_code_file(*p)) {
    const auto before = base::read_file(*p);
    mine = &found_.try_emplace(sb_.display(*p), Shrunk{before.value_or(""), false, {}, {}}).first->second;
    const auto loss = lost_code(*p, mine->before, content);
    if (loss.lines > 0 && !std::exchange(mine->asked, true)) {
      return err(fmt::format(
          "not written yet: {} lines of code would go from {} and are in no other file of the project{}. That a name is there too does not say that its code "
          "is: read it. Code that belongs in another block stays here until it is there: leave it in, and name the block that has to take it in left (or "
          "report needs_info). When your task wants it gone for good, send the same call again: the file as it was is kept.",
          loss.lines, sb_.display(*p), loss.names.empty() ? "" : ": " + loss.names));
    }
    mine->loss = loss;
    if (loss.lines > 0 && mine->copy.empty()) mine->copy = keep_copy(*p, mine->before);
  }
  if (role_ == Role::Worker && sb_.flat() && !unmet_before_) unmet_before_ = unmet_names();
  if (auto r = base::write_file(*p, content); !r) return err(r.error().message);
  written_.insert(sb_.display(*p));
  std::string kept;
  if (mine != nullptr && mine->loss.lines > 0) {
    kept = fmt::format("; {} lines of code are gone from the project with it, {}", mine->loss.lines,
                       mine->copy.empty() ? std::string("and the file as it was could not be kept") : "the file as it was is kept as " + mine->copy);
  }
  return ok(fmt::format("wrote {} ({} bytes){}", sb_.display(*p), content.size(), kept));
}

}  // namespace kk::agents
