#pragma once
// Helpers for Karkas tests: fixtures, golden files, temporary directories.
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#ifdef _WIN32
// The tests set variables with POSIX setenv/unsetenv; the Windows runtime has _putenv_s (docs/adr/0046).
inline int setenv(const char* name, const char* value, int overwrite) {
  if (overwrite == 0 && std::getenv(name) != nullptr) return 0;
  return _putenv_s(name, value);
}
inline int unsetenv(const char* name) { return _putenv_s(name, ""); }
#endif

namespace kk::test {

namespace fs = std::filesystem;

fs::path source_dir();
fs::path fixture(std::string_view name);  // tests/fixtures/<name>
fs::path golden(std::string_view name);   // tests/golden/<name>
std::string read(const fs::path& p);
void write(const fs::path& p, std::string_view content);
void copy_tree(const fs::path& from, const fs::path& to);

// Compares `actual` with a golden file. With KK_UPDATE_GOLDEN=1 in the
// environment the golden file is (re)written instead and the check passes.
bool matches_golden(std::string_view name, std::string_view actual);

// A unique empty directory under the build tree, removed on destruction
// (kept when KK_KEEP_TMP=1).
class TempDir {
 public:
  explicit TempDir(std::string_view tag = "t");
  ~TempDir();
  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;
  [[nodiscard]] const fs::path& path() const { return path_; }
  fs::path operator/(std::string_view rel) const { return path_ / rel; }

 private:
  fs::path path_;
};

// A variable of the environment for as long as this lives, then what it was before.
class Env {
 public:
  Env(const char* name, const std::string& value) : name_(name) {
    if (const char* x = std::getenv(name)) before_ = x;
    ::setenv(name, value.c_str(), 1);
  }
  ~Env() { before_ ? ::setenv(name_, before_->c_str(), 1) : ::unsetenv(name_); }
  Env(const Env&) = delete;
  Env& operator=(const Env&) = delete;

 private:
  const char* name_;
  std::optional<std::string> before_;
};

// A folder nobody may look into for as long as this lives. `works`: not for root, who may always, and not on Windows.
class ClosedFolder {
 public:
  explicit ClosedFolder(fs::path dir) : dir_(std::move(dir)) {
    fs::create_directories(dir_);
    fs::permissions(dir_, fs::perms::none);
  }
  ~ClosedFolder() {
    std::error_code ec;
    fs::permissions(dir_, fs::perms::owner_all, ec);
  }
  ClosedFolder(const ClosedFolder&) = delete;
  ClosedFolder& operator=(const ClosedFolder&) = delete;
  [[nodiscard]] bool works() const {
    std::error_code ec;
    (void)fs::exists(dir_ / "x", ec);
    return static_cast<bool>(ec);
  }

 private:
  fs::path dir_;
};

// Copies a fixture into a fresh temp dir and returns it.
class FixtureCopy : public TempDir {
 public:
  explicit FixtureCopy(std::string_view fixture_name);
};

}  // namespace kk::test
