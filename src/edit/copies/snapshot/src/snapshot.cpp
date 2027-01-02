#include "kk/edit/snapshot.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <optional>
#include <set>
#include <string_view>
#include <system_error>

#include "kk/base/hash.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/export.hpp"
#include "store.hpp"

namespace kk::edit {

namespace {

// What the window and the chats remember of themselves: it is no work, and an undo leaves it alone.
bool is_of_the_window(std::string_view path) {
  static constexpr std::array<std::string_view, 8> kFiles = {".karkas/.gitignore", ".karkas/now.ksl", ".karkas/chat.jsonl", ".karkas/cleared.json",
                                                              ".karkas/bends.json", ".karkas/prototype.json", ".karkas/accepted.json", ".karkas/build.lock"};
  return std::ranges::contains(kFiles, path) || path.starts_with(".karkas/layout/") || path.starts_with(".karkas/cache/") || path.starts_with(".karkas/mcp/") || path.starts_with(".karkas/index.db");
}

// What gives an AI its Karkas: made after a snapshot it is no part of the work, and without it the next message would have no way back.
bool connects_an_ai(std::string_view path) {
  static constexpr std::array<std::string_view, 8> kFiles = {".mcp.json",        ".claude/settings.json", ".cursor/mcp.json",      ".qwen/settings.json",
                                                              "opencode.json",    ".vscode/mcp.json",      ".gemini/settings.json", ".codex/config.toml"};
  return std::ranges::contains(kFiles, path);
}

struct Scan {
  std::map<std::string, Kept> files;
  std::vector<std::string> left_out;
  std::int64_t clock = 0;
};

std::int64_t ticks(fs::file_time_type t) { return static_cast<std::int64_t>(t.time_since_epoch().count()); }

// Looks at files and remembers what it saw. One that has the size and the time it had in `known` is not read again, unless it was written
// about when `known` was made: a second change within the same tick of the clock would be missed. With a store what is new goes into it.
class Eye {
 public:
  Eye(fs::path root, const Manifest* known, const Store* into) : root_(std::move(root)), known_(known), into_(into) {}

  VoidResult look(const std::string& path, Scan& out) const {
    std::error_code ec;
    const auto file = root_ / path;
    const auto status = fs::symlink_status(file, ec);
    if (ec || (status.type() != fs::file_type::regular && status.type() != fs::file_type::symlink)) return {};  // gone meanwhile
    if (!can_keep(path)) {
      out.left_out.push_back(path);
      return {};
    }
    Kept k;
    if (status.type() == fs::file_type::symlink) {
      k.link = fs::read_symlink(file, ec).generic_string();
      if (!ec && !k.link.empty()) out.files.emplace(path, std::move(k));
      return {};
    }
    k.size = fs::file_size(file, ec);
    if (ec) return {};
    if (k.size > kLargestKept) {
      out.left_out.push_back(path);
      return {};
    }
    k.written = ticks(fs::last_write_time(file, ec));
#ifndef _WIN32
    k.runs = (status.permissions() & fs::perms::owner_exec) != fs::perms::none;
    k.mode = static_cast<int>(status.permissions() & fs::perms::all);
#endif
    if (known_ != nullptr) {
      const auto margin = ticks(fs::file_time_type(std::chrono::duration_cast<fs::file_time_type::duration>(std::chrono::seconds(2))));
      const auto was = known_->files.find(path);
      if (was != known_->files.end() && was->second.link.empty() && was->second.size == k.size && was->second.written == k.written && k.written < known_->clock - margin) {
        k.hash = was->second.hash;
      }
    }
    if (k.hash.empty()) {
      const auto bytes = base::read_file(file);
      if (!bytes) {  // nobody may read it: it stays as it is, and is named
        out.left_out.push_back(path);
        return {};
      }
      k.hash = base::xxh3_hex(*bytes);
      k.size = bytes->size();
      if (into_ != nullptr) {
        if (auto kept = into_->keep(k.hash, *bytes); !kept) return std::unexpected(kept.error());
      }
    }
    out.files.emplace(path, std::move(k));
    return {};
  }

  // The files of the project.
  [[nodiscard]] Result<Scan> all() const {
    Scan out;
    out.clock = ticks(fs::file_time_type::clock::now());
    const auto list = going_out(root_, {});
    if (!list) return out;  // nothing is left of it
    for (const auto& path : list->files) {
      if (is_of_the_window(path)) continue;
      if (auto seen = look(path, out); !seen) return std::unexpected(seen.error());
    }
    return out;
  }

  // And those `m` has that are there and no longer listed: git leaves them out since. An undo writes over them.
  [[nodiscard]] Result<Scan> with(Scan out, const Manifest& m) const {
    for (const auto& [path, k] : m.files) {
      if (out.files.contains(path) || std::ranges::contains(out.left_out, path)) continue;
      if (auto seen = look(path, out); !seen) return std::unexpected(seen.error());
    }
    return out;
  }

 private:
  fs::path root_;
  const Manifest* known_;
  const Store* into_;
};

Changed compare(const std::map<std::string, Kept>& was, const std::map<std::string, Kept>& is, const std::vector<std::string>& big) {
  Changed out;
  for (const auto& [path, k] : is) {
    const auto it = was.find(path);
    if (it == was.end()) {
      if (!connects_an_ai(path)) out.added.push_back(path);
    } else if (!it->second.same(k)) out.edited.push_back(path);
  }
  for (const auto& [path, k] : was) {
    if (!is.contains(path) && !std::ranges::contains(big, path)) out.removed.push_back(path);
  }
  return out;
}

std::optional<Manifest> newest(const Store& store) {
  const auto ids = store.ids();
  for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
    if (auto m = store.load(*it)) return std::move(*m);
  }
  return std::nullopt;
}

// `to`: the one an undo goes back to, nullptr = an ordinary snapshot.
Result<Snapshot> take(const fs::path& root, const Store& store, const std::string& label, const std::string& chat, const Manifest* to) {
  if (auto ready = store.prepare(root); !ready) return std::unexpected(ready.error());
  const auto last = newest(store);
  const Eye eye(root, last ? &*last : nullptr, &store);
  auto now = eye.all();
  if (now && to != nullptr) now = eye.with(std::move(*now), *to);
  if (!now) return std::unexpected(now.error());
  // Of the last one what an undo has put aside: the project is no longer that.
  if (last && to == nullptr && last->is.back_to.empty() && last->is.chat == chat && last->is.left_out == now->left_out && compare(last->files, now->files, {}).empty()) {
    auto same = *last;
    if (!label.empty() && label != same.is.label) {
      same.is.label = label;
      same.is.at = base::unix_now();
      if (auto saved = store.save(same); !saved) return std::unexpected(saved.error());
    }
    return same.is;
  }
  Manifest m;
  const auto ids = store.ids();
  const auto back_to = to == nullptr ? std::string() : to->is.id;
  m.is = {fmt::format("S-{:04}", ids.empty() ? 1 : std::stoi(ids.back().substr(2)) + 1), label, chat, back_to, base::unix_now(), now->files.size(), now->left_out};
  m.clock = now->clock;
  m.files = std::move(now->files);
  // A hash taken from the last one names a file somebody may have thrown away.
  for (const auto& [path, k] : m.files) {
    if (!k.link.empty() || store.has(k)) continue;
    const auto bytes = base::read_file(root / path);
    if (!bytes || base::xxh3_hex(*bytes) != k.hash) return fail("snapshot", path + " changed while it was kept: try again");
    if (auto kept = store.keep(k.hash, *bytes); !kept) return std::unexpected(kept.error());
  }
  if (auto saved = store.save(m); !saved) return std::unexpected(saved.error());
  store.shorten(kMostSnapshots, back_to);
  return m.is;
}

VoidResult lay(const Store& store, const fs::path& file, const Kept& k) {
  std::error_code ec;
  if (!k.link.empty()) {
    fs::create_directories(file.parent_path(), ec);
    fs::remove(file, ec);
    fs::create_symlink(k.link, file, ec);
    if (ec) return fail("snapshot", "cannot make the link " + file.string() + ": " + ec.message());
    return {};
  }
  const auto bytes = base::read_file(store.object(k));
  if (!bytes) return fail("snapshot", "the snapshot lost what was in " + file.string());
  if (fs::is_symlink(file, ec)) fs::remove(file, ec);  // it is written, not what it points to
#ifndef _WIN32
  const bool made_again = !fs::exists(file, ec);
#endif
  if (auto written = base::write_file(file, *bytes); !written) return written;
#ifndef _WIN32
  if (made_again && k.mode >= 0) fs::permissions(file, static_cast<fs::perms>(k.mode), fs::perm_options::replace, ec);
  fs::permissions(file, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, k.runs ? fs::perm_options::add : fs::perm_options::remove, ec);
#endif
  return {};
}

bool is_rule_of_git(const std::string& path) { return path == ".gitignore" || path.ends_with("/.gitignore"); }

fs::path lock_of(const Store& store) { return store.folder() / "lock"; }

}  // namespace

fs::path snapshot_folder(const fs::path& root) { return base::data_home() / "karkas" / "snapshots" / base::xxh3_hex(base::normalize(root).generic_string()); }

Result<Snapshot> take_snapshot(const fs::path& root_in, const std::string& label, const std::string& chat) {
  const auto root = base::normalize(root_in);
  const Store store(snapshot_folder(root));
  const base::FileLock lock(lock_of(store));  // before anything is written: on Windows two who replace one file at once stop each other
  return take(root, store, label, chat, nullptr);
}

Result<std::vector<Snapshot>> snapshots(const fs::path& root) {
  const Store store(snapshot_folder(root));
  std::vector<Snapshot> out;
  for (const auto& id : store.ids()) {
    if (auto m = store.load(id)) out.push_back(std::move(m->is));
  }
  std::ranges::reverse(out);
  return out;
}

Result<Changed> changed_since(const fs::path& root_in, const std::string& id) {
  const auto root = base::normalize(root_in);
  const Store store(snapshot_folder(root));
  const auto m = store.load_or_next(id);
  if (!m) return std::unexpected(m.error());
  const Eye eye(root, &*m, nullptr);
  auto now = eye.all();
  if (now) now = eye.with(std::move(*now), *m);
  if (!now) return std::unexpected(now.error());
  return compare(m->files, now->files, now->left_out);
}

Result<std::string> undo_target(const fs::path& root_in) {
  const auto root = base::normalize(root_in);
  const Store store(snapshot_folder(root));
  auto ids = store.ids();
  std::optional<Scan> now;
  while (!ids.empty()) {
    const auto id = ids.back();
    ids.pop_back();
    const auto m = store.load(id);
    if (!m) continue;
    if (!m->is.back_to.empty()) {  // everything newer than where that undo went was put aside by it
      while (!ids.empty() && ids.back() != m->is.back_to && std::ranges::contains(ids, m->is.back_to)) ids.pop_back();
      continue;
    }
    const Eye eye(root, &*m, nullptr);
    if (!now) {
      auto s = eye.all();
      if (!s) return std::unexpected(s.error());
      now = std::move(*s);
    }
    const auto here = eye.with(*now, *m);
    if (!here) return std::unexpected(here.error());
    if (!compare(m->files, here->files, here->left_out).empty()) return id;
  }
  return std::string();
}

Result<Restored> restore(const fs::path& root_in, const std::string& id) {
  const auto root = base::normalize(root_in);
  const Store store(snapshot_folder(root));
  const base::FileLock lock(lock_of(store));
  if (auto ready = store.prepare(root); !ready) return std::unexpected(ready.error());
  const auto m = store.load(id);
  if (!m) return std::unexpected(m.error());
  // Everything is looked at before anything is touched.
  std::error_code ec;
  const auto damaged = [&](const std::string& path) { return fail("snapshot", fmt::format("{} is damaged: what was in {} is gone, so nothing was changed", id, path)); };
  for (const auto& [path, k] : m->files) {
    if (k.link.empty() && !fs::exists(store.object(k), ec)) return damaged(path);
    for (auto folder = (root / path).parent_path(); folder != root && folder.has_relative_path(); folder = folder.parent_path()) {
      if (fs::is_symlink(folder, ec) && !base::is_within(root, folder)) return fail("snapshot", fmt::format("{} lies behind a link out of the project: nothing was changed", path));
    }
  }
  const auto before = take(root, store, fmt::format("before going back to {}", id), {}, &*m);
  if (!before) return fail("snapshot", "the project as it is could not be kept, so nothing was changed: " + before.error().message);
  const auto is = store.load(before->id);
  if (!is) return std::unexpected(is.error());
  Restored out{id, before->id, compare(m->files, is->files, is->is.left_out), before->left_out};
  for (const auto& big : m->is.left_out) {
    if (!std::ranges::contains(out.untouched, big)) out.untouched.push_back(big);
  }
  std::ranges::sort(out.untouched);
  std::vector<std::string> back;  // to be laid
  for (const auto* list : {&out.files.edited, &out.files.removed}) {
    for (const auto& path : *list) {
      if (std::ranges::contains(out.untouched, path)) continue;
      if (const auto& k = m->files.at(path); k.link.empty() && !store.intact(k)) return damaged(path);
      back.push_back(path);
    }
  }
  const auto remove = [&](const std::string& path) {
    fs::remove(root / path, ec);
    for (auto folder = (root / path).parent_path(); folder != root && fs::is_empty(folder, ec) && !ec; folder = folder.parent_path()) fs::remove(folder, ec);
  };
  const auto lay_all = [&](bool rules) -> VoidResult {
    for (const auto& path : back) {
      if (is_rule_of_git(path) != rules) continue;
      if (auto laid = lay(store, root / path, m->files.at(path)); !laid) {
        return fail("snapshot", fmt::format("{}. The project is half of {}: karkas undo {} brings back what was there", laid.error().message, id, before->id));
      }
    }
    return {};
  };
  // The rules of git first: what the old ones leave out was there before too, no snapshot tells of it, and it stays.
  if (std::ranges::any_of(back, is_rule_of_git) || std::ranges::any_of(out.files.added, is_rule_of_git)) {
    for (const auto& path : out.files.added) {
      if (is_rule_of_git(path)) remove(path);
    }
    if (auto laid = lay_all(true); !laid) return std::unexpected(laid.error());
    const auto list = going_out(root, {});
    const auto listed = list ? std::set<std::string>(list->files.begin(), list->files.end()) : std::set<std::string>();
    std::erase_if(out.files.added, [&](const std::string& path) { return !is_rule_of_git(path) && !listed.contains(path); });
  }
  for (const auto& path : out.files.added) {
    if (!std::ranges::contains(out.untouched, path)) remove(path);
  }
  if (auto laid = lay_all(false); !laid) return std::unexpected(laid.error());
  return out;
}

VoidResult write_out(const fs::path& root, const std::string& id, const fs::path& to) {
  const Store store(snapshot_folder(root));
  const auto m = store.load_or_next(id);
  if (!m) return std::unexpected(m.error());
  std::error_code ec;
  fs::create_directories(to, ec);
  for (const auto& [path, k] : m->files) {
    if (auto laid = lay(store, to / path, k); !laid) return laid;
  }
  return {};
}

bool is_of_the_program(std::string_view path) {
  if (path.starts_with(".karkas/")) return false;
  const auto name = base::to_lower(std::string(path.substr(path.rfind('/') + 1)));
  if (name.ends_with(".md") || name.ends_with(".rst")) return false;
  if (!name.ends_with(".txt") || name == "cmakelists.txt" || name.starts_with("requirements")) return true;
  return path.contains('/') && !path.starts_with("docs/") && !path.starts_with("doc/");  // a level, a list of words
}

Result<std::string> fingerprint(const fs::path& root_in) {
  const auto root = base::normalize(root_in);
  const auto last = newest(Store(snapshot_folder(root)));
  const auto now = Eye(root, last ? &*last : nullptr, nullptr).all();
  if (!now) return std::unexpected(now.error());
  std::vector<std::pair<std::string, std::string>> items;
  for (const auto& [path, k] : now->files) {
    if (is_of_the_program(path)) items.emplace_back(path, k.link.empty() ? k.hash + (k.runs ? "x" : "") : "-> " + k.link);
  }
  return base::combine_hashes(std::move(items));
}

}  // namespace kk::edit
