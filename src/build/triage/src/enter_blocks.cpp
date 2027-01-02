#include "enter_blocks.hpp"

#include <algorithm>
#include <cstddef>
#include <regex>
#include <set>
#include <string_view>

#include "cmake_lists.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/build/repair.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

std::string from(const fs::path& dir, const fs::path& to) { return to.lexically_relative(dir).generic_string(); }

class Entering {
 public:
  explicit Entering(const project::Schema& schema)
      : schema_(schema), root_(schema.root.lexically_normal()), files_(analysis::collect_code_files(schema)), cmake_(read_cmake(root_)) {
    for (const auto& l : schema.links()) {
      const bool gives = l.kind == project::LinkKind::Data || l.kind == project::LinkKind::Event;  // whoever reads it includes its api/
      users_[gives ? l.src_block : l.dst_block].push_back(gives ? l.dst_block : l.src_block);
    }
  }

  Entered run(const std::vector<std::string>& files) {
    std::vector<std::string> blocks;
    for (const auto& f : files) {
      const auto it = std::ranges::find(files_, fs::path(f).lexically_normal().generic_string(), &analysis::CodeFile::path);
      if (it != files_.end() && !std::ranges::contains(blocks, it->block)) blocks.push_back(it->block);
    }
    for (const auto& id : blocks) {
      if (sources_of(id).empty()) continue;
      const auto to = targets_for(id, {});
      std::set<std::string> names;
      for (const auto t : to) names.insert(cmake_.targets[t].name);
      enter(id, to);
      // It links only with what it uses.
      for (const auto& used : uses_of(schema_, id)) {
        if (sources_of(used).empty()) continue;
        std::set<std::size_t> of_user;
        for (std::size_t t = 0; t < cmake_.targets.size(); ++t) {
          if (names.contains(cmake_.targets[t].name)) of_user.insert(t);
        }
        enter(used, targets_for(used, of_user));
      }
    }
    return out_;
  }

 private:
  // The sources of a block that is Karkas' own and no program of its own.
  [[nodiscard]] std::vector<fs::path> sources_of(const std::string& id) const {
    const auto* b = schema_.find(id);
    if (b == nullptr || !b->has_code() || b->external() || b->kind == project::BlockKind::Entry) return {};
    static const std::regex starts(R"((^|\n)\s*(int|auto|void)\s+main\s*\()");
    std::vector<fs::path> out;
    for (const auto& f : files_) {
      if (f.block != id || f.role != "impl" || f.skeleton || !compiled_file(f.path)) continue;
      if (std::regex_search(base::read_file(root_ / f.path).value_or(""), starts)) return {};
      out.push_back(root_ / f.path);
    }
    return out;
  }

  static bool compiled_file(const std::string& path) {
    const auto* lang = project::language_of(path);
    return lang != nullptr && lang->id == "cpp" && !project::is_interface_file(path);
  }

  // The targets that compile a file of the block, by their place in cmake_.targets.
  [[nodiscard]] std::set<std::size_t> targets_with(const std::string& id) const {
    std::set<std::size_t> out;
    for (const auto& f : files_) {
      if (f.block != id || !compiled_file(f.path)) continue;
      for (std::size_t t = 0; t < cmake_.targets.size(); ++t) {
        if (cmake_.targets[t].files.contains(root_ / f.path)) out.insert(t);
      }
    }
    return out;
  }

  [[nodiscard]] bool links_to(std::size_t a, std::size_t b) const {
    std::vector<std::size_t> open = {a};
    for (std::size_t i = 0; i < open.size(); ++i) {
      for (std::size_t t = 0; t < cmake_.targets.size(); ++t) {
        if (cmake_.targets[open[i]].links.contains(cmake_.targets[t].name) && !std::ranges::contains(open, t)) open.push_back(t);
      }
    }
    return a != b && std::ranges::contains(open, b);
  }

  [[nodiscard]] bool for_tests(const CmakeTarget& t) const {
    static const std::regex name(R"((^|[_.-])(tests?|bench(mark)?s?|examples?|demo|fuzz\w*)([_.-]|$)|(Tests?|Bench)$)");
    if (std::regex_search(t.name, name)) return true;
    return !t.files.empty() && std::ranges::all_of(t.files, [](const fs::path& f) { return project::is_test_source(f); });
  }

  // Those that have it already. Else whoever uses a block has to link with it: the targets with its users, without those that get it from
  // another one of them. Of a block nobody uses yet, the program: the one target that is made to be started.
  [[nodiscard]] std::set<std::size_t> targets_for(const std::string& id, const std::set<std::size_t>& of_user) const {
    auto out = targets_with(id);
    std::erase_if(out, [&](std::size_t t) { return for_tests(cmake_.targets[t]); });
    if (!out.empty()) return out;
    out = of_user;
    if (const auto it = users_.find(id); it != users_.end()) {
      for (const auto& user : it->second) out.merge(targets_with(user));
    }
    if (out.empty()) {
      for (const auto& b : schema_.blocks) {
        if (b.kind == project::BlockKind::Entry) out.merge(targets_with(b.id));
      }
      std::erase_if(out, [&](std::size_t t) { return !cmake_.targets[t].program || for_tests(cmake_.targets[t]); });
      if (out.empty()) {
        for (std::size_t t = 0; t < cmake_.targets.size(); ++t) {
          if (cmake_.targets[t].program && !for_tests(cmake_.targets[t])) out.insert(t);
        }
      }
      if (out.size() != 1) return {};
    }
    const auto all = out;
    std::erase_if(out, [&](std::size_t t) { return std::ranges::any_of(all, [&](std::size_t other) { return links_to(t, other) && !links_to(other, t); }); });
    return out;
  }

  // The api/ folders its files look in: its own, those of its links, and those these include in turn.
  [[nodiscard]] std::set<fs::path> headers_of(const std::string& id) const {
    auto of = uses_of(schema_, id);
    of.insert(id);
    std::set<fs::path> out;
    for (const auto& b : of) {
      const auto* block = schema_.find(b);
      if (block == nullptr || block->external() || !block->has_code()) continue;
      const auto dir = root_ / block->dir / schema_.project.dirs.api;
      if (std::ranges::any_of(files_, [&](const analysis::CodeFile& f) { return f.block == b && f.role == "api" && (root_ / f.path).parent_path() == dir; })) out.insert(dir);
    }
    return out;
  }

  [[nodiscard]] bool has_folder(std::size_t t, const fs::path& dir) const {
    for (std::size_t i = 0; i < cmake_.targets.size(); ++i) {
      if ((i == t || links_to(t, i)) && (cmake_.targets[i].includes.contains(dir) || cmake_.targets[i].includes.contains(dir / ""))) return true;
    }
    return false;
  }

  void enter(const std::string& id, const std::set<std::size_t>& to) {
    std::vector<std::string> names;  // reading the lists anew changes the places
    for (const auto t : to) names.push_back(cmake_.targets[t].name);
    for (const auto& name : names) {
      bool fresh = false;
      for (const auto& file : sources_of(id)) {
        const auto t = place_of(name);
        if (t == cmake_.targets.size() || cmake_.targets[t].files.contains(file)) continue;
        fresh = write(t, file, false) || fresh;
      }
      for (const auto& dir : headers_of(id)) {
        const auto t = place_of(name);
        // A folder only CMake knows may be this one: then only a block that was not there yet gets its own.
        if (t == cmake_.targets.size() || has_folder(t, dir) || (cmake_.targets[t].open_includes && !fresh)) continue;
        write(t, dir, true);
      }
    }
  }

  [[nodiscard]] std::size_t place_of(const std::string& name) const {
    return static_cast<std::size_t>(std::distance(cmake_.targets.begin(), std::ranges::find(cmake_.targets, name, &CmakeTarget::name)));
  }

  [[nodiscard]] bool of_a_block(const fs::path& p) const {
    return std::ranges::any_of(schema_.blocks, [&](const project::Block& b) { return !b.external() && !b.dir.empty() && base::rel_str(root_ / b.dir, p).find("..") != 0; });
  }

  // One entry more in the list of a target: beside the blocks that are there, else in a command of its own behind the target.
  bool write(std::size_t at, const fs::path& what, bool headers) {
    const auto& t = cmake_.targets[at];
    fs::path list = t.list, dir = t.dir;
    std::string text;
    for (const auto& p : headers ? t.includes_at : t.sources_at) {
      std::vector<const CmakeWord*> beside;
      for (const auto& w : p.command.words) {
        if (!base::contains(w.text, "$") && !base::contains(w.text, ";") && base::contains(w.text, "/") &&
            of_a_block((p.dir / w.text).lexically_normal())) {
          beside.push_back(&w);
        }
      }
      if (beside.empty()) continue;
      list = p.list;
      dir = p.dir;
      text = with_word(cmake_.lists.at(list), beside, from(dir, what));
      break;
    }
    if (text.empty()) text = with_command(t, from(dir, what), headers);
    // Read again before it is kept: the target has what was written, and nothing else changed.
    auto after = read_cmake(root_, {{list, text}});
    const auto now = std::ranges::find(after.targets, t.name, &CmakeTarget::name);
    if (now == after.targets.end() || after.targets.size() != cmake_.targets.size()) return false;
    auto before = headers ? t.includes : t.files;
    before.insert(what);
    if ((headers ? now->includes : now->files) != before || !base::write_file(list, text)) return false;
    out_.emplace_back(list, from(dir, what) + (headers ? " (headers)" : ""));
    cmake_ = std::move(after);
    return true;
  }

  static std::string with_word(std::string text, const std::vector<const CmakeWord*>& beside, const std::string& word) {
    const auto line_of = [&](const CmakeWord& w) {
      const auto start = w.from == 0 ? std::string::npos : text.rfind('\n', w.from - 1);
      return std::pair{start == std::string::npos ? 0 : start + 1, std::min(text.find('\n', w.to), text.size())};
    };
    const auto alone = [&](const CmakeWord& w) {
      const auto [start, end] = line_of(w);
      return base::trim(std::string_view(text).substr(start, w.from - start)).empty() && base::trim(std::string_view(text).substr(w.to, end - w.to)).empty();
    };
    const auto next = std::ranges::find_if(beside, [&](const CmakeWord* w) { return base::to_lower(w->text) > base::to_lower(word); });
    const auto& w = next != beside.end() ? **next : *beside.back();
    const auto [start, end] = line_of(w);
    if (!alone(w)) return next != beside.end() ? text.insert(w.from, word + " ") : text.insert(w.to, " " + word);
    const auto line = text.substr(start, w.from - start) + word + (end > start && text[end - 1] == '\r' ? "\r\n" : "\n");
    if (next == beside.end() && end == text.size()) return text + "\n" + line;
    return text.insert(next != beside.end() ? start : end + 1, line);
  }

  [[nodiscard]] std::string with_command(const CmakeTarget& t, const std::string& word, bool headers) const {
    auto text = cmake_.lists.at(t.list);
    const std::string nl = base::contains(text, "\r\n") ? "\r\n" : "\n";
    // Behind the target, and behind the command for the sources that Karkas put there.
    auto behind = t.behind;
    for (const auto& p : t.sources_at) {
      if (!headers || p.list != t.list || p.command.name != "target_sources") continue;
      const auto all = cmake_commands(text);
      const auto it = std::ranges::find(all, p.command.from, &CmakeCommand::from);
      const bool guarded = it != all.begin() && it + 1 < all.end() && (it - 1)->name == "if" && (it + 1)->name == "endif";
      behind = std::max(behind, guarded ? (it + 1)->to : p.command.to);
    }
    static const std::regex indented(R"((^|\n)([ \t]{1,8})\S)");
    std::smatch m;
    const std::string in = std::regex_search(text, m, indented) ? m[2].str() : "    ", out = t.maybe ? in : "";
    // A program is for itself; who links a library includes the headers its own headers include.
    const std::string who = headers && !t.program ? "PUBLIC" : "PRIVATE";
    std::string more = headers ? "" : nl + nl + "# Blocks of Karkas (blocks/): it adds the new ones here.";
    if (t.maybe) more += nl + "if(TARGET " + t.written + ")";
    more += nl + out + (headers ? "target_include_directories(" : "target_sources(") + t.written + " " + who + nl + out + in + word + nl + out + ")";
    if (t.maybe) more += nl + "endif()";
    const auto end = std::min(text.find('\n', behind), text.size());
    const auto at = end > behind && text[end - 1] == '\r' ? end - 1 : end;
    return text.insert(at, more);
  }

  const project::Schema& schema_;
  const fs::path root_;
  const std::vector<analysis::CodeFile> files_;
  std::map<std::string, std::vector<std::string>> users_;  // of each block those that include its api/
  CmakeProject cmake_;
  Entered out_;
};

}  // namespace

Entered enter_blocks(const fs::path& root, const std::vector<std::string>& files) {
  const auto schema = project::load_schema(root);
  if (!schema || base::contains(base::read_file(root / "CMakeLists.txt").value_or(""), "\n# karkas-hash:")) return {};  // the one Karkas makes is made anew
  return Entering(*schema).run(files);
}

}  // namespace kk::build
