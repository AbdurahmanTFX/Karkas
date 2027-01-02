// What the commands of a build say of the files of a project, the headers among them (docs/adr/0133).
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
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
  fs::path file;
  Told told;
};
using Commands = std::vector<Command>;

// The file is read once as long as it stays the same: a build of thousands of files writes megabytes, and each look at the code asks.
std::shared_ptr<const Commands> commands_in(const fs::path& file) {
  struct Read {
    fs::path file;
    std::uintmax_t size = 0;
    fs::file_time_type time;
    std::shared_ptr<const Commands> commands;
  };
  static std::mutex mu;
  static std::vector<Read> known;
  constexpr std::size_t kMost = 4;
  std::error_code ec;
  Read now{file, fs::file_size(file, ec), {}, nullptr};
  if (!ec) now.time = fs::last_write_time(file, ec);
  if (ec) return nullptr;
  const std::lock_guard lock(mu);
  const auto it = std::ranges::find_if(known, [&](const Read& r) { return r.file == now.file && r.size == now.size && r.time == now.time; });
  if (it != known.end()) return it->commands;
  const auto text = base::read_file(file);
  const auto entries = text ? entries_of(*text) : std::nullopt;
  auto out = std::make_shared<Commands>();
  Places places;
  for (const auto& e : entries.value_or(std::vector<Entry>{})) out->push_back({places.at(e.file), told_by(e.command, e.file, places)});
  now.commands = std::move(out);
  std::erase_if(known, [&](const Read& r) { return r.file == file; });
  if (known.size() >= kMost) known.erase(known.begin());
  known.push_back(now);
  return now.commands;
}

// A number may not change what is read, a bracket or nothing at all may; "ring.hpp" and <ring.hpp> name a file to include.
bool tells(const std::string& value) { return value.empty() || value.find_first_of("(){}[];\"<") != std::string::npos; }

constexpr int kUnknown = -2, kOutside = -1;

class Project {
 public:
  Project(const fs::path& root, const std::vector<Source>& sources) : root_(base::normalize(root)) {
    for (const auto& s : sources) {
      const int id = static_cast<int>(files_.size());
      files_.push_back({s.path, {}});
      ids_.emplace(s.path, id);
      by_name_[s.path.substr(s.path.rfind('/') + 1)].push_back(id);
    }
    for (std::size_t i = 0; i < sources.size(); ++i) {
      for (const auto& inc : sources[i].includes) files_[i].includes.push_back(include_id(inc));
    }
    said_.resize(files_.size());
  }

  void add(const Commands& commands) {
    for (const auto& c : commands) {
      const auto at = from_root(c.file);
      const auto id = at ? ids_.find(*at) : ids_.end();
      if (id == ids_.end()) {
        for (const int f : brought_by(c)) ways_[way_of(c.told)].push_back(f);
        continue;
      }
      said_[id->second].own.insert(c.told.lang);
      ways_[way_of(c.told)].push_back(id->second);
      for (const auto& f : c.told.forced) {
        if (const int forced = known(f); forced != kUnknown) ways_[way_of(c.told)].push_back(forced);
      }
    }
  }

  std::map<std::string, FileBuild> read() {
    for (const auto& [way, files] : ways_) follow(*way, files);
    std::map<std::string, FileBuild> out;
    for (std::size_t i = 0; i < files_.size(); ++i) {
      const auto& s = said_[i];
      const auto& langs = s.own.empty() ? s.through : s.own;
      FileBuild b;
      if (langs.size() == 1) b.lang = *langs.begin();
      for (const auto& [inc, to] : s.includes) {
        auto& means = b.includes[includes_[inc].written];
        for (const int f : to) means.push_back(files_[f].path);
        std::ranges::sort(means);
      }
      if (s.macros) b.macros = *s.macros;
      if (b != FileBuild{}) out.emplace(files_[i].path, std::move(b));
    }
    return out;
  }

 private:
  struct File {
    std::string path;
    std::vector<int> includes;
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
  // Where a command looks for what is included, and what it defines.
  struct Way {
    std::string lang;
    std::vector<int> quoted, folders;
    std::map<std::string, std::string> macros;
    auto operator<=>(const Way&) const = default;
  };
  struct Said {
    std::set<std::string> own, through;    // the languages of its commands, and of those that reach it
    std::map<int, std::set<int>> includes;  // include -> files; none: outside
    std::optional<std::map<std::string, std::string>> macros;
  };

  std::optional<std::string> from_root(const fs::path& p) const {
    const auto rel = p.lexically_relative(root_).generic_string();
    if (rel.empty() || rel == ".." || rel.starts_with("../") || fs::path(rel).is_absolute()) return std::nullopt;
    return rel == "." ? std::string() : rel;
  }

  int known(const fs::path& p) const {
    const auto at = from_root(p);
    const auto it = at ? ids_.find(*at) : ids_.end();
    return it == ids_.end() ? kUnknown : it->second;
  }

  // The files of the project a compiled file includes that is none of them: a unity build, what moc wrote. An old list names files that are gone.
  std::vector<int> brought_by(const Command& c) {
    std::vector<int> out;
    const auto text = base::read_file(c.file);
    for (const auto& inc : text ? includes_in(*text) : std::vector<std::string>()) {
      if (inc.size() < 3 || (inc[0] != '"' && inc[0] != '<')) continue;
      const fs::path name = inc.substr(1, inc.size() - 2);
      std::vector<fs::path> folders = c.told.folders;
      if (inc[0] == '"') folders.insert(folders.begin(), c.told.quoted.begin(), c.told.quoted.end());
      if (inc[0] == '"') folders.insert(folders.begin(), c.file.parent_path());
      for (const auto& f : folders) {  // a folder before a whole path is none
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

  const Way* way_of(const Told& told) {
    Way w{told.lang, {}, {}, {}};
    for (const auto& f : told.quoted) w.quoted.push_back(folder_id(f));
    for (const auto& f : told.folders) w.folders.push_back(folder_id(f));
    std::ranges::copy_if(told.macros, std::inserter(w.macros, w.macros.end()), [](const auto& m) { return tells(m.second); });
    return &*all_ways_.insert(std::move(w)).first;
  }

  // The file an include finds in this folder; kOutside: one that is not the project's, kUnknown: none.
  int in_folder(int folder, const Include& inc) {
    const auto& f = folders_[folder];
    if (f.path) {
      const auto at = f.path->empty() ? inc.name : *f.path + "/" + inc.name;
      if (const auto x = ids_.find(inc.climbs ? fs::path(at).lexically_normal().generic_string() : at); x != ids_.end()) return x->second;
    }
    return there(f.at, inc.name) ? kOutside : kUnknown;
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
    if (x.sign == '"') {
      const auto slash = files_[file].path.rfind('/');
      const int beside = folder_id(slash == std::string::npos ? root_ : root_ / files_[file].path.substr(0, slash));
      if (const int found = in_folder(beside, x); found != kUnknown) return found;
    }
    const auto [it, fresh] = found_.try_emplace({&way, inc}, kUnknown);
    if (!fresh) return it->second;
    for (const auto* list : {&way.quoted, &way.folders}) {
      if (list == &way.quoted && x.sign != '"') continue;
      for (const int f : *list) {
        if (const int found = in_folder(f, x); found != kUnknown) return it->second = found;
      }
    }
    return kUnknown;
  }

  void follow(const Way& way, std::vector<int> open) {
    std::vector<bool> seen(files_.size());
    while (!open.empty()) {
      const int f = open.back();
      open.pop_back();
      if (seen[f]) continue;
      seen[f] = true;
      auto& said = said_[f];
      said.through.insert(way.lang);
      if (!said.macros) said.macros = way.macros;
      else std::erase_if(*said.macros, [&](const auto& m) { const auto it = way.macros.find(m.first); return it == way.macros.end() || it->second != m.second; });
      for (const int written : std::vector(files_[f].includes)) {
        int inc = written;
        if (includes_[inc].sign == 0) {  // LIB_CONFIG_H of -DLIB_CONFIG_H="lib.h"
          const auto m = way.macros.find(includes_[inc].name);
          if (m == way.macros.end() || (!m->second.starts_with('"') && !m->second.starts_with('<'))) continue;
          inc = include_id(m->second);
        }
        const int to = find(way, f, inc);
        if (to == kUnknown) continue;
        auto& means = said.includes[inc];
        if (to == kOutside) continue;
        means.insert(to);
        open.push_back(to);
      }
    }
  }

  fs::path root_;
  std::vector<File> files_;
  std::unordered_map<std::string, int> ids_;
  std::unordered_map<std::string, std::vector<int>> by_name_;
  std::vector<Include> includes_;
  std::unordered_map<std::string, int> include_ids_;
  std::vector<Folder> folders_;
  std::unordered_map<std::string, int> folder_ids_;
  std::set<Way> all_ways_;
  std::map<const Way*, std::vector<int>> ways_;  // with the files their commands compile
  std::map<std::pair<const Way*, int>, int> found_;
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
