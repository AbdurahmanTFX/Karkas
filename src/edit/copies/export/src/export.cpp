#include "kk/edit/export.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

#include "kk/analysis/code_files.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

using Files = std::set<std::string, std::less<>>;

// A name or a pattern with one star, as .karkas/.gitignore has them.
bool fits(std::string_view pattern, std::string_view name) {
  if (pattern.ends_with('/')) pattern.remove_suffix(1);
  const auto star = pattern.find('*');
  if (star == std::string_view::npos) return pattern == name;
  const auto before = pattern.substr(0, star), after = pattern.substr(star + 1);
  return name.size() >= before.size() + after.size() && name.starts_with(before) && name.ends_with(after);
}

// A folder of things a language or a build makes for itself, whether git was told so or not.
bool is_made(const fs::path& dir) {
  static constexpr std::array<std::string_view, 12> kMade = {".git", ".hg", ".svn", "node_modules", "__pycache__", ".venv", "venv", "_deps", ".cache", ".pytest_cache", ".mypy_cache", ".ruff_cache"};
  std::error_code ec;
  return std::ranges::contains(kMade, dir.filename().string()) || project::is_build_dir(dir) || fs::exists(dir / "CACHEDIR.TAG", ec);
}

// The files under `from` by walking. `everything`: with what is made from others and what only this computer needs.
void walk(const fs::path& root, const fs::path& from, bool everything, Files& out) {
  std::vector<std::string> own;  // what Karkas keeps out of git
  if (const auto text = base::read_file(root / ".karkas" / ".gitignore"); text && !everything) {
    for (const auto& line : base::split(*text, '\n')) {
      if (!line.starts_with('#')) own.emplace_back(base::trim(line));
    }
  }
  std::error_code next, ec;
  for (fs::recursive_directory_iterator it(from, fs::directory_options::skip_permission_denied, next), end; !next && it != end; it.increment(next)) {
    const auto name = it->path().filename().string();
    const auto kind = it->symlink_status(ec).type();
    const bool folder = kind == fs::file_type::directory;
    if (!everything) {
      const bool made = name == ".git" || (folder && is_made(it->path()));  // the .git of a module is a file
      const bool kept_here = it->path().parent_path() == root / ".karkas" && std::ranges::any_of(own, [&](const auto& p) { return fits(p, name); });
      if (made || kept_here) {
        if (folder) it.disable_recursion_pending();
        continue;
      }
    }
    if (kind == fs::file_type::regular || kind == fs::file_type::symlink) out.insert(it->path().lexically_relative(root).generic_string());
  }
}

Files files_of_project(const fs::path& root, bool everything) {
  Files out;
  if (!everything) {
    base::RunOptions o;
    o.argv = {"git", "ls-files", "-z", "-t", "--cached", "--others", "--exclude-standard"};  // "? path" is one nobody added
    o.cwd = root;
    o.max_output = std::size_t{64} << 20;
    o.errors_apart = true;  // what git says to its user is no part of the answer
    if (const auto r = base::run(o); r && r->ok()) {
      std::error_code ec;
      std::map<std::string, bool, std::less<>> made;  // by folder
      const auto in_made = [&](const std::string& f) {
        for (auto slash = f.find('/'); slash != std::string::npos; slash = f.find('/', slash + 1)) {
          const auto dir = f.substr(0, slash);
          const auto [it, asked] = made.try_emplace(dir, false);
          if (asked) it->second = is_made(root / dir);
          if (it->second) return true;
        }
        return false;
      };
      for (const auto& line : base::split(r->output, '\0')) {
        if (line.size() < 3) continue;
        const auto f = line.substr(2);
        if (line.starts_with("? ") && in_made(f)) continue;
        const auto kind = fs::symlink_status(root / f, ec).type();
        if (kind == fs::file_type::directory) walk(root, root / f, false, out);  // a module of git
        else if (kind == fs::file_type::regular || kind == fs::file_type::symlink) out.insert(f);
      }
    }
  }
  if (out.empty()) walk(root, root, everything, out);  // no git, or a folder its repository leaves out
  return out;
}

// The block, everything in it, and every block these use, however far.
std::set<std::string> closed(const project::Schema& s, const std::string& block) {
  std::map<std::string, std::vector<std::string>> uses;
  for (const auto& l : s.links()) uses[l.declared_in].push_back(l.src_block == l.declared_in ? l.dst_block : l.src_block);
  std::set<std::string> out;
  std::vector<std::string> open = {block};
  while (!open.empty()) {
    const auto id = std::move(open.back());
    open.pop_back();
    const auto* b = s.find(id);
    if (b == nullptr || !out.insert(id).second) continue;
    open.insert(open.end(), b->children.begin(), b->children.end());
    const auto& more = uses[id];
    open.insert(open.end(), more.begin(), more.end());
  }
  return out;
}

Files files_of_blocks(const project::Schema& s, const std::set<std::string>& blocks, const Files& all) {
  std::map<std::string, std::string, std::less<>> at;  // the folder of each block
  for (const auto& b : s.blocks) at.emplace(b.dir, b.id);
  std::set<std::string> around;  // the groups they lie in: only the card
  for (const auto& id : blocks) {
    for (auto& a : s.ancestors(id)) around.insert(std::move(a));
  }
  Files out;
  for (const auto& f : all) {
    const bool top = !base::contains(f, "/");
    if (top && (f == "project.ksl" || f == project::kWordsFile || f == ".gitignore" || f.starts_with("LICENSE") || f.starts_with("COPYING"))) out.insert(f);
    for (auto slash = f.rfind('/'); slash != std::string::npos && slash > 0; slash = f.rfind('/', slash - 1)) {
      const auto owner = at.find(std::string_view(f).substr(0, slash));
      if (owner == at.end()) continue;
      if (blocks.contains(owner->second) || (around.contains(owner->second) && f.substr(slash + 1) == "block.ksl")) out.insert(f);
      break;
    }
  }
  for (const auto& f : analysis::collect_code_files(s)) {  // code that lies elsewhere
    if (blocks.contains(f.block) && all.contains(f.path)) out.insert(f.path);
  }
  return out;
}

bool looks_secret(std::string_view path) {
  const auto name = base::to_lower(std::string(path.substr(path.rfind('/') + 1)));
  static constexpr std::array<std::string_view, 8> kNames = {"id_rsa", "id_ed25519", "id_ecdsa", "credentials.json", ".npmrc", ".pypirc", ".netrc", ".git-credentials"};
  static constexpr std::array<std::string_view, 5> kEnds = {".pem", ".key", ".p12", ".pfx", ".keystore"};
  if (name == ".env" || name.starts_with(".env.")) return !name.ends_with(".example") && !name.ends_with(".sample") && !name.ends_with(".template");
  return std::ranges::find(kNames, name) != kNames.end() || name.starts_with("secrets.") || std::ranges::any_of(kEnds, [&](auto e) { return name.ends_with(e); });
}

}  // namespace

Result<Outgoing> going_out(const fs::path& root, const ExportChoice& choice) {
  Outgoing out;
  auto files = files_of_project(root, choice.everything && choice.block.empty());
  if (choice.block.empty()) {
    out.name = base::normalize(root).filename().string();
  } else {
    const auto s = project::load_schema(root);
    if (!s) return std::unexpected(s.error());
    if (s->find(choice.block) == nullptr) return fail("export", "there is no block '" + choice.block + "'");
    out.name = choice.block.substr(choice.block.rfind('.') + 1);
    const auto blocks = closed(*s, choice.block);
    for (const auto& id : blocks) {
      if (id != choice.block && !project::Schema::is_under(choice.block, id) && s->find(id)->has_code()) out.used.push_back(id);
    }
    files = files_of_blocks(*s, blocks, files);
    out.start = std::ranges::none_of(blocks, [&](const auto& id) { return s->find(id)->kind == project::BlockKind::Entry; });
  }
  if (files.empty()) return fail("export", "there is nothing in " + root.string());
  if (out.name.empty()) out.name = "project";
  std::error_code ec;
  for (const auto& f : files) {
    if (looks_secret(f)) out.secrets.push_back(f);
    if (fs::is_symlink(root / f, ec)) continue;
    if (const auto n = fs::file_size(root / f, ec); !ec) out.bytes += n;
  }
  out.files.assign(files.begin(), files.end());
  return out;
}

fs::path export_file(const fs::path& root, const Outgoing& what) {
  const auto folder = base::normalize(root).parent_path();
  std::error_code ec;
  auto file = folder / (what.name + ".zip");
  for (int i = 2; fs::exists(file, ec); ++i) file = folder / fmt::format("{} ({}).zip", what.name, i);
  return file;
}

Result<Zipped> export_zip(const fs::path& root, const Outgoing& what, const fs::path& file, const base::ZipStep& step) {
  std::vector<base::ZipEntry> all;
  all.reserve(what.files.size());
  for (const auto& f : what.files) all.push_back({what.name + "/" + f, root / f});
  if (what.start) {
    const auto dirs = project::load_schema(root).transform([](const auto& s) { return s.project.dirs.blocks; }).value_or("blocks");
    all.push_back({fmt::format("{}/{}/app/block.ksl", what.name, dirs), {}, "@block app\npurpose starts the program\nkind    entry\nthread  main\n"});
  }
  return base::write_zip(file, all, step);
}

std::string size_text(std::uint64_t bytes) {
  static constexpr std::array<const char*, 4> kUnits = {"KB", "MB", "GB", "TB"};
  if (bytes < 1000) return fmt::format("{} B", bytes);
  auto n = static_cast<double>(bytes) / 1000;
  std::size_t u = 0;
  for (; n >= 999.5 && u + 1 < kUnits.size(); ++u) n /= 1000;
  return fmt::format(fmt::runtime(n < 9.95 ? "{:.1f} {}" : "{:.0f} {}"), n, kUnits[u]);
}

}  // namespace kk::edit
