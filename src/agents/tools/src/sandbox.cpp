#include "kk/agents/sandbox.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/handed.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/project_files.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <regex>
#include <set>

namespace kk::agents {

namespace fs = std::filesystem;

namespace {

// What other blocks read of an imported block: its headers, or its files in a language without headers,
// whose public part is the contract (ADR 0051).
bool is_header(const fs::path& p) { return project::is_contract_file(p); }
// A file that only declares (a C/C++ header, .pyi, .d.ts): read-only when the run may not touch the api.
bool declares_only(const fs::path& p) { return project::is_interface_file(p); }
// What a worker never writes in the folder of its block: the card, the pins of its people, the guide Karkas writes, the
// tester's folders.
std::vector<fs::path> not_the_workers(const fs::path& dir, const project::Dirs& dirs) {
  std::vector<fs::path> out;
  for (const auto& p : {fs::path("block.ksl"), fs::path("pins.ksl"), fs::path("AGENTS.md"), fs::path("CLAUDE.md"), fs::path(dirs.tests) / "contract", fs::path(dirs.mocks)}) {
    out.push_back(base::normalize(dir / p));
  }
  return out;
}

}  // namespace

Sandbox::Sandbox(const project::Schema& schema, std::string block, Role role)
    : block_(std::move(block)), role_(role), project_(base::normalize(schema.root)) {
  const auto& dirs = schema.project.dirs;
  dirs_ = dirs;
  const auto* b = schema.find(block_);
  bool group = b != nullptr && b->kind == project::BlockKind::Group;
  for (const auto& x : schema.blocks) known_.push_back(x.id);
  own_ = base::normalize(group ? schema.root / "tests" / "integration" / block_ : schema.block_dir(block_));
  // An imported block works on the files of its card where they are (ADR 0027): paths from the
  // project root, which is its first root (so display() shows them as the card and the compiler do).
  imported_ = b != nullptr && !group && b->external();
  entry_ = b != nullptr && b->kind == project::BlockKind::Entry;
  read_roots_.push_back({"", "", imported_ ? project_ : own_});
  const bool flat = flat_ = (b != nullptr ? project::flat_block(schema.project, *b) : project::flat_blocks(schema.project)) && !imported_;
  auto neighbor_root = [&](const project::Block& x, bool user) {
    const auto dir = schema.block_dir(x.id);
    const bool whole = project::flat_block(schema.project, x) && !x.external();
    return Root{x.id, whole ? std::string() : dirs.api, base::normalize(whole ? dir : dir / dirs.api), user};
  };
  if (imported_) {
    for (const auto& x : schema.blocks) {
      for (const auto& f : x.file_list()) listed_owner_[base::normalize(project_ / f)] = x.id;
    }
    // Every role reads all files of the card. The tester of an imported block is the behaviour tester
    // (ADR 0029), whose prompt says to read the code the workers changed; with the headers only it could
    // read nothing of a block that is one .cpp (bugs.txt 24). It still writes none of them (resolve_imported).
    for (const auto& f : b->file_list()) {
      own_files_.push_back(f);
      own_listed_.insert(base::normalize(project_ / f));
    }
    internal_dirs_ = {base::normalize(project_ / ".karkas"), base::normalize(project_ / dirs.blocks), base::normalize(project_ / "build")};
  }
  // The headers an imported block reads of another imported block.
  auto add_headers = [&](const project::Block& x) {
    if (!imported_ || !x.external()) return;
    for (const auto& f : x.file_list()) {
      if (is_header(f)) read_listed_.insert(base::normalize(project_ / f));
    }
  };
  auto add_api = [&](const std::string& id) {
    const auto* x = schema.find(id);
    if (x == nullptr || !x->has_code()) return;
    read_roots_.push_back(neighbor_root(*x, false));
    neighbors_.push_back(id);
    add_headers(*x);
  };
  const auto links = schema.links();  // once: the users' loop below asks for every block of the schema
  std::vector<std::string> neighbors = project::allowed_api_blocks(schema, block_, links);
  for (const auto& x : schema.blocks) {
    if (x.kind == project::BlockKind::Shared) neighbors.push_back(x.id);
  }
  std::sort(neighbors.begin(), neighbors.end());
  neighbors.erase(std::unique(neighbors.begin(), neighbors.end()), neighbors.end());
  for (const auto& n : neighbors) {
    if (n != block_) add_api(n);
  }
  // A worker also reads the api/ of the blocks that use its own: when its contract changes it
  // must see how the users call it (read-only; not put into its context).
  if (role == Role::Worker && !group) {
    for (const auto& x : schema.blocks) {
      if (x.id == block_ || !x.has_code()) continue;
      if (std::find(neighbors.begin(), neighbors.end(), x.id) != neighbors.end()) continue;
      auto sup = project::allowed_api_blocks(schema, x.id, links);
      if (std::find(sup.begin(), sup.end(), block_) == sup.end()) continue;
      read_roots_.push_back(neighbor_root(x, true));
      users_.push_back(x.id);
      add_headers(x);
    }
    if (flat && b != nullptr) {
      for (const auto& h : project::handed_data(schema, *b)) {
        const bool known = std::any_of(read_roots_.begin(), read_roots_.end(), [&](const Root& r) { return r.label == h.source; });
        const auto* x = schema.find(h.source);
        if (known || x->external()) continue;
        read_roots_.push_back(neighbor_root(*x, true));
        sources_.push_back(h.source);
      }
    }
  }
  if (imported_) {
    // Writing: the files of the card only (resolve_imported); no folder of its own.
  } else if (group) {
    write_roots_.push_back(own_);
  } else if (role == Role::Worker && flat) {
    write_roots_.push_back(own_);
    deny_write_ = not_the_workers(own_, dirs);
  } else if (role == Role::Worker) {
    write_roots_.push_back(base::normalize(own_ / dirs.impl));
    write_roots_.push_back(base::normalize(own_ / dirs.tests / "unit"));
  } else if (role == Role::Tester) {
    write_roots_.push_back(base::normalize(own_ / dirs.tests / "contract"));
    write_roots_.push_back(base::normalize(own_ / dirs.mocks));
    deny_read_.push_back(base::normalize(own_ / dirs.impl));
  }
  if (role == Role::Tester) {
    // The tester never reads implementations, not even the neighbors' (12.1).
    for (const auto& n : neighbors) {
      const auto* x = schema.find(n);
      if (x != nullptr) deny_read_.push_back(base::normalize(schema.block_dir(n) / dirs.impl));
    }
  }
}

Sandbox Sandbox::project_wide(const project::Schema& schema, const std::vector<std::string>& scope, const std::vector<std::string>& extra,
                              const std::set<std::string>& frozen, bool free_api) {
  Sandbox sb;
  const auto& dirs = schema.project.dirs;
  sb.wide_ = true;
  sb.flat_ = project::flat_blocks(schema.project);
  sb.free_api_ = free_api;
  sb.scope_ = scope;
  sb.extra_ = extra;
  sb.frozen_ = frozen;
  sb.project_ = base::normalize(schema.root);
  sb.own_ = sb.project_;
  sb.dirs_ = dirs;
  sb.api_access_ = ApiAccess::Full;
  sb.read_roots_.push_back({"", "", sb.project_});
  sb.internal_dirs_ = {base::normalize(sb.project_ / ".karkas")};
  for (const auto& b : schema.blocks) {
    sb.known_.push_back(b.id);
    if (!b.has_code() || b.external()) continue;
    const auto dir = base::normalize(schema.block_dir(b.id));
    sb.block_dirs_[b.id] = dir;
    sb.api_dirs_[b.id] = base::normalize(dir / dirs.api);
    if (!project::in_scope(scope, b.id)) continue;
    if (sb.flat_ || project::flat_block(schema.project, b)) {
      sb.write_roots_.push_back(dir);
      for (auto& p : not_the_workers(dir, dirs)) sb.deny_write_.push_back(std::move(p));
      continue;
    }
    sb.write_roots_.push_back(base::normalize(dir / dirs.impl));
    sb.write_roots_.push_back(base::normalize(dir / dirs.tests / "unit"));
    sb.write_roots_.push_back(sb.api_dirs_[b.id]);
  }
  for (const auto& f : extra) sb.extra_write_.push_back(base::normalize(sb.project_ / f));
  if (scope.empty()) sb.extra_write_.push_back(base::normalize(sb.project_ / "cmake" / "user.cmake"));
  return sb;
}

Sandbox Sandbox::tests_only(const project::Schema& schema, const std::vector<std::string>& blocks, const std::string& test_dir) {
  auto sb = project_wide(schema, blocks, {}, {}, false);
  sb.tests_only_ = true;
  sb.role_ = Role::Tester;
  sb.test_dir_ = test_dir;
  sb.api_access_ = ApiAccess::None;
  sb.write_roots_.clear();
  sb.deny_write_.clear();
  for (const auto& id : blocks) {
    const auto* b = schema.find(id);
    if (b == nullptr || !b->has_code()) continue;
    if (b->external()) sb.imported_ = true;
    else sb.write_roots_.push_back(base::normalize(schema.block_dir(id) / schema.project.dirs.tests / "unit"));
  }
  if (sb.imported_ && !test_dir.empty()) sb.write_roots_.push_back(base::normalize(sb.project_ / test_dir));
  return sb;
}

Sandbox Sandbox::renewed(const project::Schema& schema) const {
  auto sb = tests_only_ ? tests_only(schema, scope_, test_dir_) : wide_ ? project_wide(schema, scope_, extra_, frozen_, free_api_) : Sandbox(schema, block_, role_);
  sb.kept_ = kept_;
  return sb;
}

bool Sandbox::owns(const std::string& block) const { return wide_ ? project::in_scope(scope_, block) : block == block_; }

void Sandbox::keep(const std::vector<std::string>& files) {
  for (const auto& f : files) kept_.insert(base::normalize(project_ / f));
}

Result<fs::path> Sandbox::resolve_wide(std::string p, bool write) const {
  // "physics:api/physics.hpp", as a worker writes it.
  if (auto colon = p.find(':'); colon != std::string::npos) {
    auto dir = block_dirs_.find(p.substr(0, colon));
    if (dir == block_dirs_.end()) return kk::fail("sandbox", fmt::format("'{}': there is no block {}", p, p.substr(0, colon)));
    p = base::rel_str(project_, dir->second) + "/" + p.substr(colon + 1);
  }
  for (const auto& part : fs::path(p)) {
    if (part == "..") return kk::fail("sandbox", fmt::format("'{}': '..' is not allowed", p));
  }
  auto abs = base::normalize(project_ / p);  // resolves symlinks of existing parts
  if (!base::is_within(project_, abs)) return kk::fail("sandbox", fmt::format("'{}' resolves outside the sandbox", p));
  bool built = false;
  for (auto dir = abs; dir != project_ && dir.has_relative_path(); dir = dir.parent_path()) built = built || project::is_build_dir(dir);
  if (built || (abs != project_ && internal(abs))) {
    return kk::fail("sandbox", fmt::format("'{}': Karkas's own files, the build folder and hidden paths are outside the sandbox", p));
  }
  if (!write) return abs;
  if (std::error_code ec; fs::is_symlink(project_ / p, ec)) return kk::fail("sandbox", fmt::format("'{}' is a symlink", p));
  if (std::find(extra_write_.begin(), extra_write_.end(), abs) != extra_write_.end()) return abs;
  const bool denied = std::any_of(deny_write_.begin(), deny_write_.end(), [&](const fs::path& d) { return base::is_within(d, abs); });
  if (!denied && std::any_of(write_roots_.begin(), write_roots_.end(), [&](const fs::path& w) { return abs != w && base::is_within(w, abs); })) return abs;
  if (tests_only_) {
    if (write_roots_.empty()) return kk::fail("sandbox", fmt::format("'{}': you write nothing here, for no command of this project runs tests", p));
    std::vector<std::string> where;
    for (const auto& w : write_roots_) where.push_back(base::rel_str(project_, w) + "/");
    return kk::fail("sandbox", fmt::format("'{}': you write nothing but tests, as files in {}", p, base::join(where, ", ")));
  }
  if (abs.filename() == "block.ksl") {
    return kk::fail("sandbox", fmt::format("'{}': the cards are the design and not yours to write; when one must change, report "
                                           "needs_contract_change with the card lines in proposal",
                                           p));
  }
  if (!deny_write_.empty()) {
    return kk::fail("sandbox", fmt::format("'{}': you may write the files in the folders of {}, but no {}/contract/ and {}/", p,
                                           scope_.empty() ? std::string("the blocks") : base::join(scope_, ", ") + " (the human limited the ticket to it)",
                                           dirs_.tests, dirs_.mocks));
  }
  const std::string where = scope_.empty() ? "of every block" : fmt::format("of {} (the human limited the ticket to it)", base::join(scope_, ", "));
  return kk::fail("sandbox", fmt::format("'{}': you may write the {}/, {}/ and {}/unit/ {}{}", p, dirs_.api, dirs_.impl, dirs_.tests, where,
                                         scope_.empty() ? " and cmake/user.cmake" : ""));
}

std::vector<std::string> Sandbox::neighbor_blocks() const { return neighbors_; }

// Karkas's own files, the build folder, other blocks' folders and hidden paths: never read.
bool Sandbox::internal(const fs::path& abs) const {
  for (const auto& d : internal_dirs_) {
    if (base::is_within(d, abs)) return true;
  }
  for (const auto& part : abs.lexically_relative(project_)) {
    auto s = part.string();
    if (s.size() > 1 && s.front() == '.' && s != "..") return true;
  }
  return false;
}

void Sandbox::allow_write_dir(const fs::path& dir) { extra_write_.push_back(base::normalize(dir)); }

void Sandbox::hide_code() {
  hidden_ = true;
  std::erase_if(own_files_, [](const std::string& f) { return !declares_only(f); });
  std::erase_if(own_listed_, [](const fs::path& f) { return !declares_only(f); });
  if (imported_ || !flat_) return;
  std::error_code ec;
  for (auto it = fs::recursive_directory_iterator(own_, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    const auto rel = it->path().lexically_relative(own_);
    if (it->is_directory(ec) && it.depth() == 0 && (rel == dirs_.tests || rel == dirs_.mocks)) it.disable_recursion_pending();
    else if (it->is_regular_file(ec) && project::is_code_file(it->path()) && !declares_only(it->path())) deny_read_.push_back(base::normalize(it->path()));
  }
}

Result<fs::path> Sandbox::resolve_imported(const std::string& p, bool write) const {
  for (const auto& part : fs::path(p)) {
    if (part == "..") return kk::fail("sandbox", fmt::format("'{}': '..' is not allowed", p));
  }
  auto abs = base::normalize(project_ / p);  // resolves symlinks of existing parts
  if (!base::is_within(project_, abs)) return kk::fail("sandbox", fmt::format("'{}' resolves outside the sandbox", p));
  // The project's own test folder of an imported project's tester (ADR 0029): read and written.
  for (const auto& d : extra_write_) {
    if (!base::is_within(d, abs)) continue;
    std::error_code ec;
    if (write && fs::is_symlink(project_ / p, ec)) return kk::fail("sandbox", fmt::format("'{}' is a symlink", p));
    return abs;
  }
  const bool own = own_listed_.contains(abs);
  auto owner = listed_owner_.find(abs);
  if (write) {
    if (role_ != Role::Worker || !own) {
      std::string whose = owner != listed_owner_.end() && owner->second != block_ ? fmt::format(" ({} belongs to block {})", p, owner->second)
                                                                                  : std::string();
      return kk::fail("sandbox", fmt::format("'{}': you may change only the files of your card: {}{}. A new file, or a file of no "
                                             "block (data, configuration), comes with a card change: report "
                                             "needs_contract_change with '~ @block {}' and '+ files {}'",
                                             p, base::join(own_files_, " "), whose, block_, p));
    }
    if (declares_only(abs) && api_access_ == ApiAccess::None) {
      return kk::fail("sandbox", fmt::format("'{}': the headers of {} are read-only in this run", p, block_));
    }
    std::error_code ec;
    if (fs::is_symlink(project_ / p, ec)) return kk::fail("sandbox", fmt::format("'{}' is a symlink", p));
    return abs;
  }
  if (own || read_listed_.contains(abs) || base::is_within(own_, abs)) return abs;
  // A native neighbor's api/ (a mixed project) under its path as well as under its label.
  for (const auto& r : read_roots_) {
    if (!r.label.empty() && base::is_within(r.path, abs)) return abs;
  }
  if (abs == project_) return abs;
  if (internal(abs)) {
    return kk::fail("sandbox", fmt::format("'{}' is not readable: Karkas's own files, the build folder, the cards of other blocks "
                                           "and hidden paths are outside the sandbox",
                                           p));
  }
  if (hidden_ && owner != listed_owner_.end() && owner->second == block_) {
    return kk::fail("sandbox", fmt::format("'{}': a test of a guarantee is written from the guarantee, the code of {} is not readable", p, block_));
  }
  if (owner != listed_owner_.end()) {
    return kk::fail("sandbox", fmt::format("'{}' belongs to block {}, which is not linked to {}: of other blocks only the headers "
                                           "of the linked ones are readable",
                                           p, owner->second, block_));
  }
  std::error_code ec;
  if (fs::is_directory(abs, ec)) return abs;  // a folder: list_dir shows what in it is readable
  if (project::is_code_file(abs)) {
    return kk::fail("sandbox", fmt::format("'{}' is code of no block you may read; readable are your files ({}) and the headers "
                                           "of the blocks linked to {}",
                                           p, base::join(own_files_, " "), block_));
  }
  return abs;  // a project file that is not code and that no card lists (data, configuration)
}

std::vector<fs::path> Sandbox::search_files(const fs::path& dir) const {
  std::vector<fs::path> out;
  if (!imported_ || dir != project_) return out;
  for (const auto* set : {&own_listed_, &read_listed_}) {
    for (const auto& f : *set) {
      std::error_code ec;
      if (fs::is_regular_file(f, ec)) out.push_back(f);
    }
  }
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

Result<fs::path> Sandbox::resolve(std::string_view path, bool write) const {
  std::string p(base::trim(path));
  if (p.empty()) p = ".";
  if (p.front() == '/' || p.front() == '~' || base::contains(p, "\\")) {
    return kk::fail("sandbox", fmt::format("'{}': absolute paths are not allowed; use paths relative to the {}", p,
                                           imported_ || wide_ ? "project root" : "block"));
  }
  if (wide_) return resolve_wide(std::move(p), write);
  const Root* root = &read_roots_.front();
  auto colon = p.find(':');
  if (imported_ && colon == std::string::npos) return resolve_imported(p, write);
  if (colon != std::string::npos) {
    std::string label = p.substr(0, colon);
    std::string rest = p.substr(colon + 1);
    auto it = std::find_if(read_roots_.begin(), read_roots_.end(), [&](const Root& r) { return r.label == label; });
    if (it == read_roots_.end()) {
      // Name what is readable: an agent that only hears "no" guesses block names (DeepSeek and
      // OpenCode runs tried "game:", "core:", "common:" for a header of shared.types).
      std::vector<std::string> readable, under;
      for (const auto& r : read_roots_) {
        if (r.label.empty()) continue;
        readable.push_back(r.label);
        if (r.label.starts_with(label + ".")) under.push_back(r.label);
      }
      std::string what;
      if (std::find(known_.begin(), known_.end(), label) == known_.end()) {
        what = fmt::format("there is no block {}", label);
      } else if (!under.empty()) {
        what = fmt::format("{} is a group, which has no {}/; its blocks readable here: {}", label, dirs_.api, base::join(under, ", "));
      } else {
        what = fmt::format("block {} is not linked to {}", label, block_);
      }
      constexpr std::size_t kMaxNames = 40;
      std::string names = base::join(std::vector<std::string>(readable.begin(), readable.begin() + static_cast<std::ptrdiff_t>(
                                                                                   std::min(readable.size(), kMaxNames))),
                                     ", ");
      if (readable.size() > kMaxNames) names += fmt::format(" and {} more", readable.size() - kMaxNames);
      const bool whole = read_roots_.size() > 1 && read_roots_[1].sub.empty();
      return kk::fail("sandbox", fmt::format("'{}': {}; readable are your own folder and the {} of: {} (as '<block>:{}<file>')", p, what,
                                             whole ? std::string("files") : dirs_.api + "/", readable.empty() ? std::string("none") : names,
                                             whole ? std::string() : dirs_.api + "/"));
    }
    if (!it->sub.empty() && rest != it->sub && !rest.starts_with(it->sub + "/")) {
      return kk::fail("sandbox", fmt::format("'{}': only {}/ of other blocks is readable", p, dirs_.api));
    }
    root = &*it;
    p = it->sub.empty() ? (rest.empty() ? "." : rest) : rest == it->sub ? "." : rest.substr(it->sub.size() + 1);
  }
  for (const auto& part : fs::path(p)) {
    if (part == "..") return kk::fail("sandbox", fmt::format("'{}': '..' is not allowed", path));
  }
  auto abs = base::normalize(root->path / p);  // resolves symlinks of existing parts
  if (!base::is_within(root->path, abs)) {
    return kk::fail("sandbox", fmt::format("'{}' resolves outside the sandbox", path));
  }
  if (write) {
    if (!root->label.empty()) return kk::fail("sandbox", fmt::format("'{}': other blocks are read-only", path));
    auto api = base::normalize(own_ / dirs_.api);
    bool api_ok = role_ == Role::Worker && api_access_ != ApiAccess::None && base::is_within(api, abs);
    if (std::any_of(deny_write_.begin(), deny_write_.end(), [&](const fs::path& d) { return base::is_within(d, abs); })) {
      return kk::fail("sandbox", fmt::format("'{}': the card, the pins, {}/contract/ and {}/ are not yours to write: a change of the card is "
                                             "status=needs_contract_change with a proposal, a wrong contract test status=needs_tester",
                                             path, dirs_.tests, dirs_.mocks));
    }
    bool ok = api_ok || std::any_of(write_roots_.begin(), write_roots_.end(), [&](const fs::path& w) { return base::is_within(w, abs); });
    if (!ok) {
      if (base::is_within(api, abs)) {
        return kk::fail("sandbox", fmt::format("'{}': {}/ is the frozen contract and cannot be written; if the fix needs a "
                                               "contract change, report status=needs_contract_change with a KSL proposal",
                                               path, dirs_.api));
      }
      std::vector<std::string> allowed;
      for (const auto& w : write_roots_) allowed.push_back(base::rel_str(own_, w) + "/");
      return kk::fail("sandbox", fmt::format("'{}': writing is allowed only in {}", path, base::join(allowed, ", ")));
    }
    // Refuse writing through a symlink (even one pointing inside).
    std::error_code ec;
    if (fs::is_symlink(root->path / p, ec)) return kk::fail("sandbox", fmt::format("'{}' is a symlink", path));
  } else {
    for (const auto& d : deny_read_) {
      if (base::is_within(d, abs)) {
        return kk::fail("sandbox", fmt::format("'{}': the tester checks promises, not code: {} is not readable", path, hidden_ ? std::string("the code of the block") : dirs_.impl + "/"));
      }
    }
  }
  return abs;
}

ApiAccess Sandbox::api_access_of(const fs::path& abs) const {
  if (!wide_) return api_access_;
  for (const auto& [block, dir] : api_dirs_) {
    if (base::is_within(dir, abs)) return frozen_.contains(block) && !free_api_ ? ApiAccess::ValuesOnly : ApiAccess::Full;
  }
  return ApiAccess::None;
}

bool Sandbox::is_own_api(const fs::path& abs) const {
  if (flat_) return false;  // the fn lines of the card are the contract, no folder is frozen
  if (wide_) return std::any_of(api_dirs_.begin(), api_dirs_.end(), [&](const auto& d) { return base::is_within(d.second, abs); });
  if (imported_) return own_listed_.contains(abs) && is_header(abs);
  return base::is_within(base::normalize(own_ / dirs_.api), abs);
}

Result<fs::path> Sandbox::resolve_read(std::string_view path) const { return resolve(path, false); }
Result<fs::path> Sandbox::resolve_write(std::string_view path) const {
  auto abs = resolve(path, true);
  if (abs && kept_.contains(*abs)) {
    if (tests_only_) return kk::fail("sandbox", fmt::format("'{}': this test was there before you and stays as it is; write yours beside it, in a file of its own", path));
    return kk::fail("sandbox", fmt::format("'{}': this test shows what is still broken and stays as it is; when it asks for something wrong, report "
                                           "status=needs_tester with the flaw in cause",
                                           path));
  }
  return abs;
}

std::string Sandbox::display(const fs::path& abs) const {
  for (const auto& r : read_roots_) {
    if (!base::is_within(r.path, abs)) continue;
    auto rel = base::rel_str(r.path, abs);
    if (r.label.empty()) return rel;
    if (r.sub.empty()) return r.label + ":" + rel;
    return r.label + ":" + r.sub + (rel == "." ? "" : "/" + rel);
  }
  return abs.string();
}

}  // namespace kk::agents
