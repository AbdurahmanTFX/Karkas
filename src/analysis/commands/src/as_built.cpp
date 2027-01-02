// What the commands of a build say of the files of a project, the headers among them (docs/adr/0133).
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include "entries.hpp"
#include "kk/analysis/commands.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;

namespace {

struct Command {
  fs::path written, file;  // as the list names it, and where it is: a file may be a link
  Told told;
};
using Commands = std::vector<Command>;

// The file is read once as long as it stays the same: a build of thousands of files writes megabytes, and each look at the code asks.
// One that was just written is read again the next time: on Windows its time is known to the second, and it may be written twice in one.
std::shared_ptr<const Commands> commands_in(const fs::path& file) {
  struct Read {
    fs::path file;
    std::uintmax_t size = 0;
    fs::file_time_type time;
    bool settled = false;
    std::shared_ptr<const Commands> commands;
  };
  static std::mutex mu;
  static std::vector<Read> known;
  constexpr std::size_t kMost = 4;
  std::error_code ec;
  Read now{file, fs::file_size(file, ec), {}, false, nullptr};
  if (!ec) now.time = fs::last_write_time(file, ec);
  if (ec) return nullptr;
  now.settled = fs::file_time_type::clock::now() - now.time > std::chrono::seconds(2);
  const std::lock_guard lock(mu);
  const auto it = std::ranges::find_if(known, [&](const Read& r) { return r.settled && r.file == now.file && r.size == now.size && r.time == now.time; });
  if (it != known.end()) return it->commands;
  const auto text = base::read_file(file);
  const auto entries = text ? entries_of(*text) : std::nullopt;
  auto out = std::make_shared<Commands>();
  Places places;
  for (const auto& e : entries.value_or(std::vector<Entry>{})) out->push_back({e.file.lexically_normal(), places.at(e.file), told_by(e.command, e.file, places)});
  now.commands = std::move(out);
  std::erase_if(known, [&](const Read& r) { return r.file == file; });
  if (known.size() >= kMost) known.erase(known.begin());
  known.push_back(now);
  return now.commands;
}

// A number may not change what is read, a bracket or nothing at all may; "ring.hpp" and <ring.hpp> name a file to include.
bool tells(const std::string& value) { return value.empty() || value.find_first_of("(){}[];\"<") != std::string::npos; }

// The macros both say, with the same value.
using Macros = std::map<std::string, std::string>;
void agree(std::optional<Macros>& have, const Macros& more) {
  if (!have) have = more;
  else std::erase_if(*have, [&](const auto& m) { const auto it = more.find(m.first); return it == more.end() || it->second != m.second; });
}

bool names(std::string_view text, std::string_view macro) {
  const auto part = [&](std::size_t at) { return at < text.size() && (std::isalnum(static_cast<unsigned char>(text[at])) != 0 || text[at] == '_'); };
  for (auto at = text.find(macro); at != std::string_view::npos; at = text.find(macro, at + 1)) {
    if (!part(at - 1) && !part(at + macro.size())) return true;  // before the first letter: npos, which is none
  }
  return false;
}

// A build of thousands of files has most of them from elsewhere: those bring no file of the project.
bool fetched(const fs::path& file) { return file.generic_string().contains("/_deps/"); }

// kUnsaid: a file is there, and what it has to do with that of the project nobody can say.
constexpr int kUnsaid = -3, kUnknown = -2, kOutside = -1;

class Project {
 public:
  Project(const fs::path& root, const std::vector<Source>& sources) : root_(base::normalize(root)), root_text_(root_.generic_string()), sources_(sources) {
    std::set<std::string> folders;
    for (const auto& s : sources) {
      const int id = static_cast<int>(files_.size());
      files_.push_back({s.path, {}, -1});
      ids_.emplace(s.path, id);
      by_name_[s.path.substr(s.path.rfind('/') + 1)].push_back(id);
      const auto folder = s.path.substr(0, s.path.rfind('/') + 1);
      if (!folders.insert(folder).second) continue;
      if (const auto is = base::normalize(root_ / folder); is != (root_ / folder).parent_path()) links_.emplace(is.generic_string(), folder);
    }
    for (std::size_t i = 0; i < sources.size(); ++i) {
      for (const auto& inc : includes_in(sources[i].text)) files_[i].includes.push_back(include_id(inc));
    }
    for (const auto& x : includes_) {
      if (x.sign == 0) named_.insert(x.written);
    }
    said_.resize(files_.size());
  }

  void add(const Commands& commands) {
    for (const auto& c : commands) {
      const int as_written = known(c.written);
      const int id = as_written != kUnknown ? as_written : known(c.file);
      const auto brought = id == kUnknown ? brought_by(c) : std::vector<int>();
      if (id == kUnknown && brought.empty()) continue;
      Macros macros;
      std::ranges::copy_if(c.told.macros, std::inserter(macros, macros.end()), [](const auto& m) { return tells(m.second); });
      auto& way = ways_[way_of(c.told, macros)];
      agree(way.macros, macros);
      way.reached.insert(way.reached.end(), brought.begin(), brought.end());
      if (id == kUnknown) continue;
      said_[id].own.insert(c.told.lang);
      agree(said_[id].macros, macros);
      way.compiled.push_back(id);
      for (const auto& f : c.told.forced) {
        if (const int forced = known(f); forced != kUnknown) way.reached.push_back(forced);
      }
    }
  }

  std::map<std::string, FileBuild> read() {
    for (const auto& [way, begun] : ways_) follow(*way, begun);
    std::map<std::string, FileBuild> out;
    for (std::size_t i = 0; i < files_.size(); ++i) {
      const auto& s = said_[i];
      auto langs = s.own.empty() ? s.through : s.own;
      if (s.own.empty() && language_by_name(files_[i].path) == "cpp") langs.erase("c");  // low.h names low.hpp in an #ifdef __cplusplus
      FileBuild b;
      if (langs.size() == 1) b.lang = *langs.begin();
      for (const auto& [inc, to] : s.includes) {
        auto& means = b.includes[includes_[inc].written];
        for (const int f : to) means.push_back(files_[f].path);
        std::ranges::sort(means);
      }
      if (s.macros && !s.macros->empty()) {
        std::ranges::copy_if(*s.macros, std::inserter(b.macros, b.macros.end()), [&](const auto& m) { return names(sources_[i].text, m.first); });
      }
      if (b != FileBuild{}) out.emplace(files_[i].path, std::move(b));
    }
    return out;
  }

 private:
  struct File {
    std::string path;
    std::vector<int> includes;
    int beside = -1;  // the folder it lies in, when somebody asked
  };
  struct Include {
    std::string written, name;  // "\"a/b.hpp\"", "a/b.hpp"; the name of a macro stands in both
    char sign = 0;              // '"', '<', 0: a macro
    std::vector<int> may;       // the files of the project that end like it
    bool climbs = false;        // "../b.hpp"
  };
  struct Folder {
    fs::path at;
    std::optional<std::string> path;  // from the root; nothing: it lies outside
  };
  // Where a command looks for what is included. Thousands of commands have a few: what else one defines, the name of its file, is not in it.
  struct Way {
    std::string lang;
    std::vector<int> quoted, folders;
    Macros named;  // those that stand behind an #include
    auto operator<=>(const Way&) const = default;
  };
  struct Begun {
    std::vector<int> compiled, reached;  // the files its commands compile, and those they include without being told so by one of these
    std::optional<Macros> macros;        // what all its commands define
  };
  struct Said {
    std::set<std::string> own, through;    // the languages of its commands, and of those that reach it
    std::map<int, std::set<int>> includes;  // include -> files; none: outside
    std::optional<Macros> macros;
  };

  // Of a path without "." and "..".
  std::optional<std::string> from_root(const fs::path& p) const {
    auto at = p.generic_string();
    while (at.size() > 1 && at.ends_with('/')) at.pop_back();
    if (!at.starts_with(root_text_)) return std::nullopt;
    if (at.size() == root_text_.size()) return std::string();
    const auto under = root_text_.size() + (root_text_.ends_with('/') ? 0 : 1);  // the root of the disk has its slash
    return at[under - 1] == '/' ? std::optional(at.substr(under)) : std::nullopt;
  }

  int known(const fs::path& p) const {
    const auto at = from_root(p);
    auto it = at ? ids_.find(*at) : ids_.end();
    if (const auto link = it == ids_.end() ? links_.find(p.parent_path().generic_string()) : links_.end(); link != links_.end()) {
      it = ids_.find(link->second + p.filename().generic_string());
    }
    return it == ids_.end() ? kUnknown : it->second;
  }

  // The files of the project a compiled file includes that is none of them: a unity build, what moc wrote. An old list names files that are gone.
  std::vector<int> brought_by(const Command& c) {
    std::vector<int> out;
    const auto text = fetched(c.file) ? std::nullopt : text_at(c.file);
    if (!text) return out;
    // Folders outside of the project have none of its files.
    std::vector<fs::path> quoted, folders;
    const auto ours = [&](const fs::path& f) { return !links_.empty() || from_root(f).has_value(); };
    std::ranges::copy_if(c.told.quoted, std::back_inserter(quoted), ours);
    std::ranges::copy_if(c.told.folders, std::back_inserter(folders), ours);
    for (const auto& inc : includes_in(*text)) {
      if (inc.size() < 3 || (inc[0] != '"' && inc[0] != '<')) continue;
      const fs::path name = inc.substr(1, inc.size() - 2);
      if (!by_name_.contains(name.filename().generic_string())) continue;
      std::vector<fs::path> in{c.file.parent_path()};  // a folder before a whole path is none
      if (inc[0] == '"') in.insert(in.end(), quoted.begin(), quoted.end());
      in.insert(in.end(), folders.begin(), folders.end());
      for (const auto& f : in) {
        if (&f == &in.front() && inc[0] != '"' && name.is_relative()) continue;
        const int id = known((f / name).lexically_normal());
        if (id == kUnknown) continue;
        out.push_back(id);
        break;
      }
    }
    return out;
  }

  int include_id(const std::string& written) {
    const auto [it, fresh] = include_ids_.emplace(written, static_cast<int>(includes_.size()));
    if (!fresh) return it->second;
    Include x{written, written, 0, {}, false};
    if (written.size() > 1 && (written[0] == '"' || written[0] == '<')) {
      x.sign = written[0];
      x.name = fs::path(written.substr(1, written.size() - 2)).lexically_normal().generic_string();
      x.climbs = x.name.starts_with("../");
      std::string_view tail = x.name;
      while (tail.starts_with("../")) tail.remove_prefix(3);
      if (const auto same = by_name_.find(std::string(tail.substr(tail.rfind('/') + 1))); same != by_name_.end()) {
        for (const int f : same->second) {
          const auto& path = files_[f].path;
          if (path == tail || path.ends_with("/" + std::string(tail))) x.may.push_back(f);
        }
      }
    }
    includes_.push_back(std::move(x));
    return it->second;
  }

  int folder_id(const fs::path& p) {
    const auto [it, fresh] = folder_ids_.emplace(p.string(), static_cast<int>(folders_.size()));
    if (fresh) folders_.push_back({p, from_root(p)});
    return it->second;
  }

  const Way* way_of(const Told& told, const Macros& macros) {
    Way w{told.lang, {}, {}, {}};
    for (const auto& f : told.quoted) w.quoted.push_back(folder_id(f));
    for (const auto& f : told.folders) w.folders.push_back(folder_id(f));
    std::ranges::copy_if(macros, std::inserter(w.named, w.named.end()), [&](const auto& m) { return named_.contains(m.first); });
    return &*all_ways_.insert(std::move(w)).first;
  }

  // The file an include finds in this folder; kOutside: one that is not the project's, kUnknown: none.
  int in_folder(int folder, int include) {
    const auto [it, fresh] = here_.try_emplace((static_cast<std::uint64_t>(folder) << 32U) | static_cast<std::uint32_t>(include), kUnknown);
    if (fresh) it->second = look_in(folders_[folder], includes_[include]);
    return it->second;
  }
  int look_in(const Folder& f, const Include& inc) {
    if (f.path) {
      const auto at = f.path->empty() ? inc.name : *f.path + "/" + inc.name;
      if (const auto x = ids_.find(inc.climbs ? fs::path(at).lexically_normal().generic_string() : at); x != ids_.end()) return x->second;
    }
    return there(f.at, inc.name) ? stands_for((f.at / inc.name).lexically_normal(), inc) : kUnknown;
  }

  // A build may show its files the headers of the project in a folder of its own: as links, as copies, or as files that include the real ones.
  int stands_for(const fs::path& found, const Include& inc) const {
    const auto is = base::normalize(found);
    if (const int id = known(is); id != kUnknown) return id;
    std::error_code ec;
    if (fs::is_directory(is, ec)) return kUnknown;
    const auto text = text_at(is);
    if (!text) return kOutside;
    std::vector<int> same;
    std::ranges::copy_if(inc.may, std::back_inserter(same), [&](int f) { return sources_[f].text == *text; });
    if (!same.empty()) return same.size() == 1 ? same[0] : kUnsaid;
    const auto last = [](std::string_view path) { return path.substr(path.find_last_of("/\\") + 1); };
    bool by_name = false;
    for (const auto& next : includes_in(*text)) {
      if (next.size() < 3 || (next[0] != '"' && next[0] != '<')) continue;
      const auto name = next.substr(1, next.size() - 2);
      if (const int id = known(base::normalize(is.parent_path() / name)); std::ranges::contains(inc.may, id)) return id;
      by_name = by_name || last(name) == last(inc.name);
    }
    return by_name ? kUnsaid : kOutside;
  }

  // Folder by folder: most of the places an include is looked for in have not even the first of its folders.
  bool there(const fs::path& folder, const std::string& name) {
    for (auto slash = name.find('/');; slash = name.find('/', slash + 1)) {
      const auto at = folder.string() + "/" + name.substr(0, slash);
      const auto [it, fresh] = there_.emplace(at, false);
      if (fresh) {
        std::error_code ec;
        it->second = fs::exists(at, ec);
      }
      if (!it->second || slash == std::string::npos) return it->second;
    }
  }

  int find(const Way& way, int file, int inc) {
    const auto& x = includes_[inc];
    if (x.may.empty()) return kUnknown;  // no file of the project can be meant
    const char sign = x.sign;
    if (sign == '"') {
      if (files_[file].beside < 0) {
        const auto slash = files_[file].path.rfind('/');
        files_[file].beside = folder_id(slash == std::string::npos ? root_ : root_ / files_[file].path.substr(0, slash));
      }
      if (const int found = in_folder(files_[file].beside, inc); found != kUnknown) return found;
    }
    const auto [it, fresh] = found_.try_emplace({&way, inc}, kUnknown);
    if (!fresh) return it->second;
    for (const auto* list : {&way.quoted, &way.folders}) {
      if (list == &way.quoted && sign != '"') continue;
      for (const int f : *list) {
        if (const int found = in_folder(f, inc); found != kUnknown) return it->second = found;
      }
    }
    return kUnknown;
  }

  void follow(const Way& way, const Begun& begun) {
    std::vector<bool> seen(files_.size()), reached(files_.size());
    auto open = begun.compiled;
    for (const int f : begun.reached) {
      reached[f] = true;
      open.push_back(f);
    }
    while (!open.empty()) {
      const int f = open.back();
      open.pop_back();
      if (seen[f]) continue;
      seen[f] = true;
      auto& said = said_[f];
      for (const int written : files_[f].includes) {
        int inc = written;
        if (includes_[inc].sign == 0) {  // LIB_CONFIG_H of -DLIB_CONFIG_H="lib.h"
          const auto m = way.named.find(includes_[inc].name);
          if (m == way.named.end() || (!m->second.starts_with('"') && !m->second.starts_with('<'))) continue;
          inc = include_id(m->second);
        }
        const int to = find(way, f, inc);
        if (to == kUnknown || to == kUnsaid) continue;
        auto& means = said.includes[inc];
        if (to == kOutside) continue;
        means.insert(to);
        reached[to] = true;
        open.push_back(to);
      }
    }
    for (std::size_t f = 0; f < reached.size(); ++f) {
      if (!reached[f]) continue;
      said_[f].through.insert(way.lang);
      agree(said_[f].macros, *begun.macros);
    }
  }

  fs::path root_;
  std::string root_text_;
  const std::vector<Source>& sources_;
  std::vector<File> files_;
  std::unordered_map<std::string, std::string> links_;  // where a folder of the project really lies -> the folder, "blocks/ring/"
  std::unordered_map<std::string, int> ids_;
  std::unordered_map<std::string, std::vector<int>> by_name_;
  std::vector<Include> includes_;
  std::unordered_map<std::string, int> include_ids_;
  std::set<std::string> named_;  // the macros that stand behind an #include
  std::vector<Folder> folders_;
  std::unordered_map<std::string, int> folder_ids_;
  std::set<Way> all_ways_;
  std::map<const Way*, Begun> ways_;
  std::map<std::pair<const Way*, int>, int> found_;
  std::unordered_map<std::uint64_t, int> here_;  // folder and include -> what in_folder says
  std::unordered_map<std::string, bool> there_;
  std::vector<Said> said_;
};

}  // namespace

std::map<std::string, FileBuild> files_as_built(const fs::path& root, const project::Config& cfg, const std::vector<Source>& sources) {
  const auto file = sources.empty() ? std::nullopt : find_compile_commands(root, cfg);
  const auto commands = file ? commands_in(*file) : nullptr;
  if (!commands || commands->empty()) return {};
  Project p(root, sources);
  p.add(*commands);
  return p.read();
}

}  // namespace kk::analysis
