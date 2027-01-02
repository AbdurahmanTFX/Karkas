#pragma once
// A small git repository for a test.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/test/support.hpp"

namespace kk::test {

// `date`: of a commit made by it, "2020-01-31T12:00:00"; "" = now.
inline std::string git(const fs::path& dir, const std::vector<std::string>& args, const std::string& date = {}) {
  std::vector<std::string> argv = {"git", "-c", "user.name=o", "-c", "user.email=o@t", "-c", "commit.gpgsign=false", "-c", "core.autocrlf=false"};
  argv.insert(argv.end(), args.begin(), args.end());
  base::RunOptions o;
  o.argv = std::move(argv);
  o.cwd = dir;
  o.timeout = std::chrono::seconds(60);
  if (!date.empty()) o.env = {{"GIT_AUTHOR_DATE", date}, {"GIT_COMMITTER_DATE", date}};
  auto r = base::run(o);
  REQUIRE(r);
  REQUIRE_MESSAGE(r->ok(), r->output);
  return std::string(base::trim(r->output));
}
// Everything that changed since; the id of the commit.
inline std::string commit(const fs::path& dir, const std::string& message, const std::string& date = {}) {
  git(dir, {"add", "-A"});
  git(dir, {"commit", "-q", "--allow-empty", "-m", message}, date);
  return git(dir, {"rev-parse", "HEAD"});
}
// From now on git has a word for its user before the answer of every command that reads the index, and succeeds.
inline void make_talkative(const fs::path& dir) { git(dir, {"config", "core.fsmonitor", "/nonexistent/hook"}); }

class GitRepo {
 public:
  explicit GitRepo(std::string_view tag = "repo") : dir_(tag) { test::git(dir_.path(), {"init", "-q", "-b", "main"}); }
  [[nodiscard]] std::string git(const std::vector<std::string>& args) const { return test::git(dir_.path(), args); }
  void set(const std::string& path, const std::string& text) const { write(dir_ / path, text); }
  [[nodiscard]] std::string commit(const std::string& message) const { return test::commit(dir_.path(), message); }
  [[nodiscard]] const fs::path& path() const { return dir_.path(); }

 private:
  TempDir dir_;
};

}  // namespace kk::test
