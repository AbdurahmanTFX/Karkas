#pragma once
// Sandbox of a leaf agent (9.5): every path is normalized and checked against the
// allowed roots; "..", absolute paths and symlinks pointing outside are refused.
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "kk/agents/types.hpp"
#include "kk/base/error.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

// Access of a worker to the api/ of its own block (ADR 0020).
enum class ApiAccess {
  None,        // read-only (the tester; the worker outside tickets)
  ValuesOnly,  // frozen contract: declarations stay, values of constants may change
  Full,        // unfrozen by an approved change: the worker brings it in line with the card
  Imported,    // headers of an imported block: the public part stays, the rest is free (ADR 0027)
};

class Sandbox {
 public:
  // role Worker: read own block + api/ of linked and shared blocks; write impl/, tests/unit/.
  // Outside C/C++ (project::flat_blocks, docs/adr/0086) a block has no api/ and impl/: its files lie in its folder. A worker
  // writes all of it but the card, tests/contract/ and mocks/, and reads the files of linked blocks as "<block id>:<file>".
  // role Tester: read own block except impl/ + the same neighbor api/; write tests/contract/, mocks/.
  // Groups (integration tester): read api/ of every block under the group; write tests/integration/<group>/.
  // An imported block (`files`, ADR 0027): paths relative to the project root; read its files, the
  // headers of linked blocks and unowned files that are not code; write only the files of its card.
  Sandbox(const project::Schema& schema, std::string block, Role role);
  // The repair agent of a ticket (docs/adr/0085): the whole project, paths relative to its root. Reads everything but
  // Karkas's own files, the build folder and hidden paths; writes impl/, tests/unit/ and api/ of the blocks in `scope`
  // (none = every block), the files of `extra` (tests that do not compile) and, without a scope, cmake/user.cmake. The
  // api/ of a `frozen` block keeps its declarations unless `free_api` ([agents] auto_approve); cards are never written.
  static Sandbox project_wide(const project::Schema& schema, const std::vector<std::string>& scope, const std::vector<std::string>& extra,
                              const std::set<std::string>& frozen, bool free_api);
  [[nodiscard]] bool wide() const { return wide_; }
  [[nodiscard]] const project::Dirs& dirs() const { return dirs_; }
  // The block is the agent's own: the one of a worker, or one of the scope of a session over several.
  [[nodiscard]] bool owns(const std::string& block) const;
  // Who tries to break the repair of a bug (docs/adr/0100): reads what the repair agent reads and writes nothing but tests, in tests/unit/ of
  // `blocks`; of imported ones in `test_dir`, the folder of the project's own tests (from the project root).
  static Sandbox tests_only(const project::Schema& schema, const std::vector<std::string>& blocks, const std::string& test_dir);
  [[nodiscard]] bool writes_tests_only() const { return tests_only_; }
  // These files (from the project root) stay as they are: the tests that show what is still broken are not its worker's to change, and the
  // ones that were there not for who tries to break a repair.
  void keep(const std::vector<std::string>& files);
  // The files of a block lie in its folder, without api/ and impl/ (project::flat_blocks).
  [[nodiscard]] bool flat() const { return flat_; }
  // The same sandbox over the schema as it is now (an approved change gave the block new files or links).
  [[nodiscard]] Sandbox renewed(const project::Schema& schema) const;

  // Paths: "impl/ring.cpp" (own block), "<block id>:api/x.hpp" (neighbor api); an imported block:
  // "source/Engine.cpp" (relative to the project root).
  Result<std::filesystem::path> resolve_read(std::string_view path) const;
  Result<std::filesystem::path> resolve_write(std::string_view path) const;
  // Display form of an absolute path inside the sandbox ("impl/a.cpp" or "dsp.gain:api/gain.hpp").
  [[nodiscard]] std::string display(const std::filesystem::path& abs) const;
  [[nodiscard]] const std::filesystem::path& own_root() const { return own_; }
  [[nodiscard]] std::vector<std::string> neighbor_blocks() const;  // blocks whose api/ this one uses
  // Blocks that use this block's api/ (a worker reads their api/ to see how it is called).
  [[nodiscard]] const std::vector<std::string>& user_blocks() const { return users_; }
  // Outside C/C++: blocks whose data another block passes to this one (project::handed_data, docs/adr/0091); a worker reads them.
  [[nodiscard]] const std::vector<std::string>& source_blocks() const { return sources_; }
  [[nodiscard]] const std::string& block() const { return block_; }
  [[nodiscard]] const std::filesystem::path& project() const { return project_; }
  void set_api_access(ApiAccess a) { api_access_ = a; }
  [[nodiscard]] ApiAccess api_access() const { return api_access_; }
  [[nodiscard]] bool is_own_api(const std::filesystem::path& abs) const;
  // The access to one file of an api/: api_access(), for the repair agent that of the block the file belongs to.
  [[nodiscard]] ApiAccess api_access_of(const std::filesystem::path& abs) const;
  // An imported block: the files of its card, relative to the project root.
  [[nodiscard]] bool imported() const { return imported_; }
  // The entry block (kind entry): no block builds on it and its card lists no fn (E08), so the public
  // names of its files are no contract (bugs.txt 28).
  [[nodiscard]] bool entry() const { return entry_; }
  [[nodiscard]] const std::vector<std::string>& own_files() const { return own_files_; }
  // Files a recursive grep reads under `dir`. An imported block searching from the project root reads
  // its files and the headers it may read, not the whole tree; empty: walk the folder.
  [[nodiscard]] std::vector<std::filesystem::path> search_files(const std::filesystem::path& dir) const;
  // An imported project's tester writes its behaviour test into the project's own test folder
  // ([test] dir, ADR 0029): files under `dir` (absolute) become readable and writable.
  void allow_write_dir(const std::filesystem::path& dir);
  // Of the files of the block only its tests and those that do nothing but declare can be read: for a test that is written from
  // what the block guarantees (docs/adr/0095).
  void hide_code();

 private:
  Sandbox() = default;
  Result<std::filesystem::path> resolve_wide(std::string path, bool write) const;
  struct Root {
    std::string label;  // "" for the own block, block id for neighbors
    std::string sub;    // the folder a neighbor's files are named under: "api", "" where a block keeps them in its own folder
    std::filesystem::path path;
    bool user = false;  // a block that uses this one (readable, not part of the context)
  };
  Result<std::filesystem::path> resolve(std::string_view path, bool write) const;
  Result<std::filesystem::path> resolve_imported(const std::string& path, bool write) const;
  [[nodiscard]] bool internal(const std::filesystem::path& abs) const;
  std::string block_;
  Role role_ = Role::Worker;
  std::filesystem::path project_;
  std::filesystem::path own_;
  std::vector<Root> read_roots_;
  std::vector<std::filesystem::path> write_roots_;
  std::vector<std::filesystem::path> deny_read_;  // impl/ for the tester
  std::vector<std::filesystem::path> deny_write_;  // the card and the tester's folders, where the whole folder is writable
  project::Dirs dirs_;  // the names of the folders of a block in this project
  ApiAccess api_access_ = ApiAccess::None;
  std::vector<std::string> users_;
  std::vector<std::string> sources_;
  std::vector<std::string> neighbors_;  // blocks whose api/ (or headers) this one reads
  std::vector<std::string> known_;      // every block id of the schema, for the messages
  // An imported block (ADR 0027): absolute paths of its files and of the headers of other blocks it
  // may read; the owner of every file a card lists; folders no agent reads (.karkas, build, blocks).
  bool imported_ = false;
  bool entry_ = false;
  bool hidden_ = false;  // hide_code()
  std::vector<std::string> own_files_;
  std::set<std::filesystem::path> own_listed_;
  std::set<std::filesystem::path> read_listed_;
  std::map<std::filesystem::path, std::string> listed_owner_;
  std::vector<std::filesystem::path> internal_dirs_;
  std::vector<std::filesystem::path> extra_write_;  // allow_write_dir
  // project_wide(): the folder and the api/ folder of every block with code, and what it was made with.
  bool wide_ = false;
  bool flat_ = false;
  bool free_api_ = false;
  std::vector<std::string> scope_, extra_;
  bool tests_only_ = false;  // tests_only(), made with scope_ and test_dir_
  std::string test_dir_;
  std::set<std::filesystem::path> kept_;  // keep()
  std::set<std::string> frozen_;
  std::map<std::string, std::filesystem::path> block_dirs_, api_dirs_;
};

}  // namespace kk::agents
