#include "cmake_lists.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <optional>
#include <regex>
#include <string_view>
#include <system_error>
#include <utility>

#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

namespace kk::build {

namespace fs = std::filesystem;

namespace {

bool blank(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }
bool in_name(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; }

// [[ ... ]] and [=[ ... ]=]: its inside and where it ends; nothing when `at` begins none.
std::optional<std::pair<std::string, std::size_t>> bracket(const std::string& t, std::size_t at) {
  std::size_t i = at + 1;
  while (i < t.size() && t[i] == '=') ++i;
  if (at >= t.size() || t[at] != '[' || i >= t.size() || t[i] != '[') return std::nullopt;
  const auto close = "]" + std::string(i - at - 1, '=') + "]";
  const auto end = t.find(close, i + 1);
  if (end == std::string::npos) return std::nullopt;
  return std::pair{t.substr(i + 1, end - i - 1), end + close.size()};
}

// Behind a comment that begins at `at`.
std::size_t behind_comment(const std::string& t, std::size_t at) {
  if (const auto b = bracket(t, at + 1)) return b->second;
  return std::min(t.find('\n', at), t.size());
}

// What the names of variables stand for; a list is split.
using Values = std::map<std::string, std::vector<std::string>>;

struct Meant {
  std::vector<std::string> words;
  bool open = false;  // a name in it that only CMake knows
};

Meant meant(std::string text, const Values& values) {
  Meant out;
  static const std::regex inner(R"(\$\{([^${}]*)\})");
  for (std::smatch m; std::regex_search(text, m, inner);) {
    const auto it = values.find(m[1]);
    if (it == values.end()) {
      out.open = true;
      return out;
    }
    text = m.prefix().str() + base::join(it->second, ";") + m.suffix().str();
  }
  static const std::regex here(R"(^\$<BUILD_INTERFACE:(.*)>$)");
  if (std::smatch m; std::regex_match(text, m, here)) text = m[1].str();
  if (base::contains(text, "$")) {
    out.open = !text.starts_with("$<INSTALL_INTERFACE:");
    return out;
  }
  for (auto& w : base::split(text, ';')) out.words.push_back(std::move(w));
  return out;
}

std::string as_regex(std::string_view pattern) {
  std::string out;
  for (const char c : pattern) {
    if (c == '*') out += "[^/]*";
    else if (c == '?') out += "[^/]";
    else if (std::string_view(".+()[]{}^$|\\").find(c) != std::string_view::npos) out += std::string("\\") + c;
    else out += c;
  }
  return out;
}

std::vector<std::string> files_of(const fs::path& pattern, bool below) {
  const auto dir = pattern.parent_path().generic_string();
  fs::path from;
  for (const auto& part : pattern.parent_path()) {
    if (part.string().find_first_of("*?[") != std::string::npos) break;
    from /= part;
  }
  const bool deep = below || from != pattern.parent_path();
  const std::regex fits(as_regex(dir) + (below ? "/(.*/)?" : "/") + as_regex(pattern.filename().string()));
  std::vector<std::string> out;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(from, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    if (ec) break;
    if (it->is_directory(ec)) {
      const auto name = it->path().filename().string();
      if (!deep || name == ".git" || name == ".karkas" || name == "node_modules") it.disable_recursion_pending();
    } else if (auto file = it->path().generic_string(); std::regex_match(file, fits)) {
      out.push_back(std::move(file));
    }
  }
  std::ranges::sort(out);
  return out;
}

class Reader {
 public:
  Reader(CmakeProject& out, const fs::path& root, const std::map<fs::path, std::string>& instead) : out_(out), root_(root), instead_(instead) {}

  void list(const fs::path& file, const fs::path& dir, Values& values, std::vector<fs::path>& includes) {
    if (out_.lists.contains(file) || base::rel_str(root_, file).starts_with("..")) return;
    const auto it = instead_.find(file);
    const Result<std::string> text = it != instead_.end() ? it->second : base::read_file(file);
    if (!text) return;
    out_.lists[file] = *text;
    values["CMAKE_CURRENT_SOURCE_DIR"] = {dir.generic_string()};
    values["CMAKE_CURRENT_LIST_DIR"] = {file.parent_path().generic_string()};
    const auto commands = cmake_commands(*text);
    run({commands, file, dir, values, includes}, 0, commands.size(), {});
  }

 private:
  struct At {
    const std::vector<CmakeCommand>& commands;
    const fs::path& file;
    const fs::path& dir;
    Values& values;
    std::vector<fs::path>& includes;  // include_directories() of this folder
  };
  struct Under {
    bool condition = false, loop = false;
    std::size_t behind = 0;  // behind the end of the outermost of them
  };

  static std::size_t end_of(const std::vector<CmakeCommand>& commands, std::size_t at, std::size_t to) {
    const auto& name = commands[at].name;
    int depth = 0;
    for (auto i = at; i < to; ++i) {
      if (commands[i].name == name) ++depth;
      if (commands[i].name == "end" + name && --depth == 0) return i;
    }
    return to;
  }

  void run(const At& at, std::size_t from, std::size_t to, const Under& under) {
    for (auto i = from; i < to; ++i) {
      const auto& c = at.commands[i];
      if (c.name == "function" || c.name == "macro") {
        i = end_of(at.commands, i, to);
      } else if (c.name == "if" || c.name == "while" || c.name == "foreach") {
        const auto end = end_of(at.commands, i, to);
        auto in = under;
        if (in.behind == 0) in.behind = end < to ? at.commands[end].to : c.to;
        // if(TARGET x): the way to add to a target that may not be there.
        const bool target = c.name == "if" && c.words.size() == 2 && c.words[0].text == "TARGET";
        if (c.name == "foreach") {
          in.loop = true;
          loop(at, i, end, in);
        } else {
          in.condition = in.condition || !target;
          run(at, i + 1, end, in);
        }
        i = end;
      } else {
        one(at, c, under);
      }
    }
  }

  void loop(const At& at, std::size_t from, std::size_t end, const Under& under) {
    const auto& c = at.commands[from];
    if (c.words.empty()) return;
    std::vector<std::string> items;
    bool lists = false;
    for (std::size_t i = 1; i < c.words.size(); ++i) {
      const auto& w = c.words[i].text;
      if (w == "IN" || w == "ITEMS" || w == "RANGE") {
        lists = false;
      } else if (w == "LISTS") {
        lists = true;
      } else if (lists) {
        if (const auto it = at.values.find(w); it != at.values.end()) items.insert(items.end(), it->second.begin(), it->second.end());
      } else {
        std::ranges::move(meant(w, at.values).words, std::back_inserter(items));
      }
    }
    for (const auto& item : items) {
      at.values[c.words[0].text] = {item};
      run(at, from + 1, end, under);
    }
    at.values.erase(c.words[0].text);
  }

  Meant words(const At& at, const CmakeCommand& c, std::size_t from) const {
    Meant out;
    for (auto i = from; i < c.words.size(); ++i) {
      auto m = meant(c.words[i].text, at.values);
      out.open = out.open || m.open;
      std::ranges::move(m.words, std::back_inserter(out.words));
    }
    return out;
  }

  static fs::path path(const At& at, const std::string& word) {
    const fs::path p(word);
    return (p.is_absolute() ? p : at.dir / p).lexically_normal();
  }

  CmakeTarget* target(const std::string& name) {
    const auto it = std::ranges::find(out_.targets, name, &CmakeTarget::name);
    return it == out_.targets.end() ? nullptr : &*it;
  }

  void add_files(const At& at, CmakeTarget& t, const CmakeCommand& c, std::size_t from, const Under& under) {
    for (const auto& w : words(at, c, from).words) {
      if (const auto* lang = project::language_of(fs::path(w)); lang != nullptr && lang->id == "cpp") t.files.insert(path(at, w));
    }
    if (!under.condition && !under.loop) t.sources_at.push_back({at.file, at.dir, c});
  }

  void make(const At& at, const CmakeCommand& c, const Under& under) {
    const auto name = meant(c.words[0].text, at.values);
    if (under.loop || name.words.size() != 1) return;
    for (const auto& w : c.words) {
      if (w.text == "ALIAS" || w.text == "IMPORTED" || w.text == "INTERFACE") return;
    }
    auto* t = target(name.words[0]);
    if (t == nullptr) {
      out_.targets.push_back({});
      t = &out_.targets.back();
      t->name = name.words[0];
      t->written = c.words[0].text;
      t->program = c.name == "add_executable";
      t->list = at.file;
      t->dir = at.dir;
      t->behind = under.behind != 0 ? under.behind : c.to;
      t->maybe = under.condition;
      t->includes.insert(at.includes.begin(), at.includes.end());
    } else if (t->list == at.file) {  // made anew in another branch
      t->behind = std::max(t->behind, under.behind != 0 ? under.behind : c.to);
    }
    add_files(at, *t, c, 1, under);
  }

  void set(const At& at, const CmakeCommand& c, const Under& under) {
    auto w = words(at, c, 1).words;
    for (const char* tail : {"CACHE", "PARENT_SCOPE"}) w.erase(std::ranges::find(w, tail), w.end());
    auto& v = at.values[c.words[0].text];
    if (!under.condition) v.clear();  // of the branches each may be the one
    v.insert(v.end(), w.begin(), w.end());
  }

  void change_list(const At& at, const CmakeCommand& c) {
    if (c.words.size() < 2) return;
    const auto& how = c.words[0].text;
    auto& v = at.values[c.words[1].text];
    const auto w = words(at, c, 2).words;
    if (how == "APPEND" || how == "PREPEND") {
      v.insert(how == "APPEND" ? v.end() : v.begin(), w.begin(), w.end());
    } else if (how == "REMOVE_ITEM") {
      std::erase_if(v, [&](const std::string& x) { return std::ranges::contains(w, x); });
    } else if (how == "FILTER" && w.size() == 3) {
      try {
        const std::regex fits(w[2]);
        std::erase_if(v, [&](const std::string& x) { return std::regex_search(x, fits) != (w[0] == "INCLUDE"); });
      } catch (const std::regex_error&) {
        v.clear();
      }
    }
  }

  void glob(const At& at, const CmakeCommand& c) {
    auto& v = at.values[c.words[1].text];
    v.clear();
    const auto w = words(at, c, 2).words;
    for (std::size_t i = 0; i < w.size(); ++i) {
      if (w[i] == "RELATIVE") ++i;
      else if (w[i] != "CONFIGURE_DEPENDS" && w[i] != "FOLLOW_SYMLINKS") std::ranges::move(files_of(path(at, w[i]), c.words[0].text == "GLOB_RECURSE"), std::back_inserter(v));
    }
  }

  void look_in(const At& at, const CmakeCommand& c, const Under& under) {
    const auto name = meant(c.words[0].text, at.values);
    auto* t = name.words.size() == 1 ? target(name.words[0]) : nullptr;
    if (t == nullptr) return;
    const auto w = words(at, c, 1);
    t->open_includes = t->open_includes || w.open;
    bool own = true;
    for (const auto& x : w.words) {
      if (x == "PRIVATE" || x == "PUBLIC" || x == "INTERFACE") own = x != "INTERFACE";
      else if (own && x != "SYSTEM" && x != "BEFORE" && x != "AFTER") t->includes.insert(path(at, x));
    }
    if (!under.condition && !under.loop) t->includes_at.push_back({at.file, at.dir, c});
  }

  void one(const At& at, const CmakeCommand& c, const Under& under) {
    if (c.words.empty()) return;
    if (c.name == "set") {
      set(at, c, under);
    } else if (c.name == "list") {
      change_list(at, c);
    } else if (c.name == "file") {
      if (c.words.size() > 2 && c.words[0].text.starts_with("GLOB")) glob(at, c);
    } else if (c.name == "aux_source_directory") {
      if (c.words.size() == 2) at.values[c.words[1].text] = files_of(path(at, c.words[0].text) / "*.c*", false);
    } else if (c.name == "project") {
      at.values["PROJECT_NAME"] = {c.words[0].text};
      at.values["PROJECT_SOURCE_DIR"] = {at.dir.generic_string()};
      at.values.try_emplace("CMAKE_PROJECT_NAME", std::vector{c.words[0].text});
    } else if (c.name == "add_executable" || c.name == "add_library") {
      make(at, c, under);
    } else if (c.name == "target_sources") {
      const auto name = meant(c.words[0].text, at.values);
      if (auto* t = name.words.size() == 1 ? target(name.words[0]) : nullptr) add_files(at, *t, c, 1, under);
    } else if (c.name == "target_include_directories") {
      look_in(at, c, under);
    } else if (c.name == "include_directories") {
      const auto w = words(at, c, 0);
      for (const auto& x : w.words) at.includes.push_back(path(at, x));
      for (auto& t : out_.targets) {
        if (t.list == at.file) t.includes.insert(at.includes.begin(), at.includes.end()), t.open_includes = t.open_includes || w.open;
      }
    } else if (c.name == "target_link_libraries") {
      const auto name = meant(c.words[0].text, at.values);
      if (auto* t = name.words.size() == 1 ? target(name.words[0]) : nullptr) std::ranges::move(words(at, c, 1).words, std::inserter(t->links, t->links.end()));
    } else if (c.name == "add_subdirectory" || c.name == "include") {
      const auto w = meant(c.words[0].text, at.values);
      if (w.words.size() != 1) return;
      const auto to = path(at, w.words[0]);
      if (c.name == "include") {
        list(to, at.dir, at.values, at.includes);
        at.values["CMAKE_CURRENT_LIST_DIR"] = {at.file.parent_path().generic_string()};
      } else {
        auto values = at.values;
        auto includes = at.includes;
        list(to / "CMakeLists.txt", to, values, includes);
      }
    }
  }

  CmakeProject& out_;
  const fs::path& root_;
  const std::map<fs::path, std::string>& instead_;
};

}  // namespace

std::vector<CmakeCommand> cmake_commands(const std::string& t) {
  std::vector<CmakeCommand> out;
  std::size_t i = 0;
  while (i < t.size()) {
    if (t[i] == '#') {
      i = behind_comment(t, i);
      continue;
    }
    if (!in_name(t[i])) {
      ++i;
      continue;
    }
    CmakeCommand c{{}, {}, i, i};
    while (i < t.size() && in_name(t[i])) ++i;
    c.name = base::to_lower(t.substr(c.from, i - c.from));
    while (i < t.size() && (t[i] == ' ' || t[i] == '\t')) ++i;
    if (i >= t.size() || t[i] != '(') continue;
    ++i;
    for (int depth = 1; i < t.size() && depth > 0;) {
      const auto from = i;
      if (t[i] == '(' || t[i] == ')') {
        depth += t[i] == '(' ? 1 : -1;
        ++i;
      } else if (t[i] == '#') {
        i = behind_comment(t, i);
      } else if (blank(t[i])) {
        ++i;
      } else if (const auto b = bracket(t, i)) {
        c.words.push_back({b->first, from, b->second});
        i = b->second;
      } else {
        const bool quoted = t[i] == '"';
        std::string text;
        for (i += quoted ? 1 : 0; i < t.size(); ++i) {
          if (t[i] == '\\' && i + 1 < t.size()) {
            text += t[++i];
            continue;
          }
          if (quoted ? t[i] == '"' : blank(t[i]) || t[i] == '(' || t[i] == ')' || t[i] == '#' || t[i] == '"') break;
          text += t[i];
        }
        if (quoted && i < t.size()) ++i;
        c.words.push_back({text, from, i});
      }
    }
    c.to = i;
    out.push_back(std::move(c));
  }
  return out;
}

CmakeProject read_cmake(const fs::path& root, const std::map<fs::path, std::string>& instead) {
  CmakeProject out;
  Values values;
  for (const char* name : {"CMAKE_SOURCE_DIR", "PROJECT_SOURCE_DIR"}) values[name] = {root.generic_string()};
  std::vector<fs::path> includes;
  Reader(out, root, instead).list(root / "CMakeLists.txt", root, values, includes);
  return out;
}

}  // namespace kk::build
