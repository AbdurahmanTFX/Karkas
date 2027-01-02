#include "kk/guarantees/history.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/units.hpp"
#include "kk/base/error.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/parts.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::guarantees {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMostText = std::size_t{512} << 20;  // of the patches of a history
constexpr char kCommit = '\x1e', kField = '\x1f';

// "a/src/x.cpp", "/dev/null", "\"a/with \\303\\244.cpp\"" (quoted by git: such a name is left as it is and found nowhere)
std::string path_of(std::string_view s) {
  s = base::trim(s);
  if (s == "/dev/null") return {};
  if (s.starts_with("a/") || s.starts_with("b/")) s.remove_prefix(2);
  return std::string(s);
}

// Patches with the whole file as context say what stood there before and after.
std::vector<Commit> read_patches(std::string_view text) {
  std::vector<Commit> out;
  Commit::File* file = nullptr;
  bool body = false;
  std::string* last[2] = {nullptr, nullptr};
  while (!text.empty()) {
    const auto end = text.find('\n');
    const auto line = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    if (line.starts_with(kCommit)) {
      const auto cut = line.find(kField);
      out.push_back({std::string(line.substr(1, cut - 1)), std::string(line.substr(std::min(cut + 1, line.size()))), {}});
      file = nullptr;
      continue;
    }
    if (out.empty()) continue;
    if (line.starts_with("diff --git ")) {
      file = &out.back().files.emplace_back();
      body = false;
    } else if (file == nullptr) {
      continue;
    } else if (!body && line.starts_with("--- ")) {
      file->before = path_of(line.substr(4));
    } else if (!body && line.starts_with("+++ ")) {
      file->after = path_of(line.substr(4));
    } else if (line.starts_with("@@ ")) {
      body = true;
    } else if (body && line.starts_with('\\')) {  // no newline at the end of the file
      for (auto* t : last) {
        if (t != nullptr && t->ends_with('\n')) t->pop_back();
      }
    } else if (body && !line.empty()) {
      last[0] = line[0] == '+' ? nullptr : &file->text_before;
      last[1] = line[0] == '-' ? nullptr : &file->text_after;
      for (auto* t : last) {
        if (t != nullptr) t->append(line.substr(1)).push_back('\n');
      }
    }
  }
  for (auto& c : out) std::erase_if(c.files, [](const Commit::File& f) { return f.before.empty() && f.after.empty(); });
  return out;
}

// name -> what its code is, the overloads together
std::map<std::string, std::vector<std::string>> codes(const analysis::FileFacts& f) {
  std::map<std::string, std::vector<std::string>> out;
  for (const auto& d : f.defs) out[d.name].push_back(d.kind + d.hash);
  for (auto& [_, h] : out) std::ranges::sort(h);
  return out;
}

class Finder {
 public:
  Finder(const Assembly& now, analysis::ICodeAnalyzer& analyzer) : a_(now), analyzer_(analyzer) {
    const auto& units = a_.graph->units;
    for (std::size_t i = 0; i < units.size(); ++i) {
      by_name_[std::string(units[i].plain())].push_back(i);
      for (const auto& at : units[i].at) {
        of_file_[at.path].insert(i);
        block_of_[at.path] = units[i].block;
      }
    }
  }

  Touched of(const Commit& c) {
    Touched t;
    std::set<std::size_t> units, parts;
    std::set<std::string> blocks, outside;
    for (const auto& f : c.files) {
      const auto before = facts(f.before, f.text_before), after = facts(f.after, f.text_after);
      const auto was = codes(before), is = codes(after);
      std::set<std::string> changed, all;
      for (const auto& [name, code] : is) {
        all.insert(name);
        if (const auto it = was.find(name); it == was.end() || it->second != code) changed.insert(name);
      }
      for (const auto& [name, code] : was) {
        all.insert(name);
        if (!is.contains(name)) changed.insert(name);
      }
      const bool rest = before.rest != after.rest;
      if (changed.empty() && !rest) continue;  // comments, layout
      const auto block = home(f, all);
      if (block.empty()) {
        outside.insert(f.after.empty() ? f.before : f.after);
        continue;
      }
      blocks.insert(block);
      for (const auto& name : changed) {
        const auto u = unit(block, name, f);
        if (u) units.insert(*u);
        else ++t.gone;
      }
      std::set<std::size_t> here;
      for (const auto* path : {&f.after, &f.before}) {
        for (const auto u : of_file_.contains(*path) ? of_file_.at(*path) : std::set<std::size_t>{}) {
          here.insert(a_.of_unit[u]);
          if (rest && a_.graph->units[u].kind == "file") units.insert(u);
        }
      }
      if (here.size() == 1) parts.insert(*here.begin());
    }
    for (const auto u : units) parts.insert(a_.of_unit[u]);
    for (const auto p : parts) blocks.insert(a_.parts[p].block);
    t.units.assign(units.begin(), units.end());
    t.parts.assign(parts.begin(), parts.end());
    t.blocks.assign(blocks.begin(), blocks.end());
    t.outside.assign(outside.begin(), outside.end());
    return t;
  }

 private:
  analysis::FileFacts facts(const std::string& path, const std::string& text) {
    if (path.empty()) return {};
    analysis::CodeFile f;
    f.path = path;
    f.role = project::is_interface_file(path) ? "api" : "impl";
    return analyzer_.analyze(f, text);
  }

  // The block of a file; of one that is not there any more, where most of its functions are.
  std::string home(const Commit::File& f, const std::set<std::string>& names) const {
    for (const auto* path : {&f.after, &f.before}) {
      if (const auto it = block_of_.find(*path); it != block_of_.end()) return it->second;
    }
    std::map<std::string, int> count;
    for (const auto& n : names) {
      std::set<std::string> blocks;
      if (const auto it = by_name_.find(n); it != by_name_.end()) {
        for (const auto u : it->second) blocks.insert(a_.graph->units[u].block);
      }
      for (const auto& b : blocks) ++count[b];
    }
    const auto best = std::ranges::max_element(count, {}, [](const auto& x) { return x.second; });
    return best == count.end() ? std::string() : best->first;
  }

  std::optional<std::size_t> unit(const std::string& block, const std::string& name, const Commit::File& f) const {
    const auto it = by_name_.find(name);
    if (it == by_name_.end()) return std::nullopt;
    std::optional<std::size_t> found;
    for (const auto u : it->second) {
      if (a_.graph->units[u].block != block) continue;
      if (std::ranges::any_of(a_.graph->units[u].at, [&](const analysis::CodeSpan& s) { return s.path == f.after || s.path == f.before; })) return u;
      if (!found) found = u;
    }
    return found;
  }

  const Assembly& a_;
  analysis::ICodeAnalyzer& analyzer_;
  std::map<std::string, std::vector<std::size_t>> by_name_;
  std::map<std::string, std::set<std::size_t>> of_file_;
  std::map<std::string, std::string> block_of_;
};

// A project without its formulas: every block whole, or divided as its card or the program says.
struct Bare {
  Bare(const Assembly& now, bool divided) : schema(*now.schema) {
    for (auto& b : schema.blocks) {
      auto parts = std::move(b.parts);
      b = project::without_formula(std::move(b));
      if (!divided || !b.has_code()) continue;
      for (auto& p : parts) p.code.clear();
      b.parts = parts.empty() ? divide(*now.graph, b.id).parts : std::move(parts);
    }
    a = assemble(schema, *now.graph);
  }
  project::Schema schema;
  Assembly a;
};

long long median(std::vector<long long> v) {
  if (v.empty()) return 0;
  std::ranges::sort(v);
  return v.size() % 2 == 1 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2;
}

}  // namespace

Result<std::vector<Commit>> commits_of(const fs::path& root, int most, const std::string& range) {
  if (range.starts_with('-')) return fail("git", "a range of commits, not an option: " + range);
  base::RunOptions o;
  o.argv = {"git", "-c", "core.quotePath=false", "-c", "diff.noprefix=false", "-c", "diff.mnemonicPrefix=false", "log", "--no-merges", "--no-color", "--no-ext-diff", "--no-textconv", "-M", "--relative",
            "--format=%x1e%H%x1f%s", "-U1000000", "-p", "-n", std::to_string(std::max(1, most))};
  if (!range.empty()) o.argv.push_back(range);
  o.argv.emplace_back("--");
  // Without paths the commits that change no code are there too: how many they are is a part of the answer.
  o.cwd = root;
  o.errors_apart = true;  // what git says to its user is no part of the answer
  o.max_output = kMostText;
  auto r = base::run(o);
  if (!r) return std::unexpected(r.error());
  if (!r->ok()) return fail("git", "git log: " + base::truncate_utf8(base::trim(r->complaint()), 400));
  auto out = read_patches(r->output);
  for (auto& c : out) {
    std::erase_if(c.files, [](const Commit::File& f) { return project::language_of(f.after.empty() ? f.before : f.after) == nullptr; });
  }
  return out;
}

Touched touched_by(const Assembly& now, const Commit& c, analysis::ICodeAnalyzer& analyzer) { return Finder(now, analyzer).of(c); }

Replay replay(const Assembly& now, const std::vector<Commit>& commits, analysis::ICodeAnalyzer& analyzer) {
  const Bare whole(now, false), divided(now, true);
  Finder finder(divided.a, analyzer);
  std::map<std::size_t, long long> of_block, of_part;
  auto tokens = [](const Assembly& a, std::size_t part, std::map<std::size_t, long long>& known) {
    const auto it = known.find(part);
    return it != known.end() ? it->second : known[part] = slice_of(a, part).tokens;
  };
  Replay out;
  for (const auto& c : commits) {
    const auto t = finder.of(c);
    if (t.parts.empty()) {
      ++out.without_code;
      continue;
    }
    Cost x{c.id, c.title, static_cast<int>(t.blocks.size()), static_cast<int>(t.parts.size()), static_cast<int>(t.units.size()), 0, 0, 0};
    for (const auto& b : t.blocks) {
      if (const auto [first, last] = whole.a.of(b); first != last) x.by_block += tokens(whole.a, first, of_block);
    }
    for (const auto p : t.parts) {
      x.by_part += tokens(divided.a, p, of_part);
      SliceOptions only;
      std::ranges::copy_if(t.units, std::back_inserter(only.only), [&](std::size_t u) { return divided.a.of_unit[u] == p; });
      x.by_function += only.only.empty() ? tokens(divided.a, p, of_part) : slice_of(divided.a, p, only).tokens;
    }
    out.costs.push_back(std::move(x));
  }
  return out;
}

std::string to_text(const Replay& r) {
  const auto n = r.costs.size();
  std::string out = fmt::format("{} commits, {} of them changed code of a block\n", n + static_cast<std::size_t>(r.without_code), n);
  if (n == 0) return out;
  std::vector<long long> blocks, parts, functions, by_block, by_part, by_function;
  for (const auto& c : r.costs) {
    blocks.push_back(c.blocks);
    parts.push_back(c.parts);
    functions.push_back(c.functions);
    by_block.push_back(c.by_block);
    by_part.push_back(c.by_part);
    by_function.push_back(c.by_function);
  }
  auto sum = [](const std::vector<long long>& v) {
    long long s = 0;
    for (const auto x : v) s += x;
    return s;
  };
  out += fmt::format("a commit touches {} block(s), {} part(s), {} function(s) (median)\n\n", median(blocks), median(parts), median(functions));
  out += fmt::format("{:<46}{:>10}{:>12}{:>14}{:>8}\n", "tokens of code to read again after a commit", "median", "mean", "all", "");
  const auto all = std::max(1LL, sum(by_block));
  auto line = [&](const char* what, const std::vector<long long>& v) {
    out += fmt::format("{:<46}{:>10}{:>12}{:>14}{:>7.0f}%\n", what, median(v), sum(v) / static_cast<long long>(n), sum(v), 100.0 * static_cast<double>(sum(v)) / static_cast<double>(all));
  };
  line("  the whole block", by_block);
  line("  its parts", by_part);
  line("  the changed functions of its parts", by_function);
  auto largest = r.costs;
  std::ranges::stable_sort(largest, std::greater{}, &Cost::by_block);
  out += "\nthe largest\n";
  for (std::size_t i = 0; i < std::min<std::size_t>(5, n); ++i) {
    const auto& c = largest[i];
    out += fmt::format("  {} {} / {} / {}  {}\n", c.commit.substr(0, 9), c.by_block, c.by_part, c.by_function, base::truncate_utf8(c.title, 90));
  }
  return out;
}

}  // namespace kk::guarantees
