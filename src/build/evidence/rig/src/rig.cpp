#include "kk/build/rig.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "kk/analysis/cmake.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/build/runner.hpp"
#include "kk/build/run.hpp"
#include "kk/build/testing.hpp"
#include "kk/edit/gen.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/schema.hpp"
#include "lines.hpp"
#include "kk/build/usual.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr const char* kHow =
    "nothing says how one test runs. A project with CMake needs nothing, nor does one whose [test] command is pytest, python -m unittest or node --test. Another one has in karkas.toml "
    "[evidence] list_command = \"prints the names of the tests, one a line\" and coverage_command = \"runs the test {test} and writes what it ran to {out} as lcov\", and build_command "
    "when something has to be built first ({build}: a folder for it)";

// The files of a project without what is made from them.
std::set<std::string> project_files(const fs::path& root, const std::string& build_dir) {
  std::set<std::string> out;
  std::error_code ec;
  auto left_out = [&](const std::string& rel) { return rel.starts_with(".karkas/") || rel.starts_with(".git/") || (!build_dir.empty() && rel.starts_with(build_dir + "/")); };
  auto walk = [&](const fs::path& from) {
    std::error_code next, kind;
    for (fs::recursive_directory_iterator it(from, fs::directory_options::skip_permission_denied, next), end; !next && it != end; it.increment(next)) {
      const auto rel = it->path().lexically_relative(root).generic_string();
      const auto name = it->path().filename().string();
      if (it->is_directory(kind) && !it->is_symlink(kind)) {
        if (left_out(rel + "/") || name == ".git" || name == "node_modules" || name == ".venv" || name == "__pycache__") it.disable_recursion_pending();
      } else {
        out.insert(rel);
      }
    }
  };
  base::RunOptions o;
  o.argv = {"git", "ls-files", "-z", "--cached", "--others", "--exclude-standard"};
  o.cwd = root;
  o.errors_apart = true;  // what git says to its user is no part of the answer
  o.max_output = std::size_t{64} << 20;
  if (const auto r = base::run(o); r && r->ok()) {
    for (const auto& f : base::split(r->output, '\0')) {
      if (left_out(f)) continue;
      const auto kind = fs::symlink_status(root / f, ec).type();
      if (kind == fs::file_type::directory) walk(root / f);  // a module of git
      else if (kind != fs::file_type::not_found) out.insert(f);
    }
  }
  if (out.empty()) walk(root);  // no git, or the project lies in a folder its repository ignores
  return out;
}

// The languages the project says, else those of its files, the most frequent first.
std::vector<std::string> languages_of(const fs::path& root, const project::Schema* schema, const std::string& build_dir) {
  std::vector<std::string> out;
  if (schema != nullptr) {
    for (const auto* l : project::project_languages(schema->project)) out.push_back(l->id);
  }
  if (!out.empty()) return out;
  std::map<std::string, int> files;
  for (const auto& f : project_files(root, build_dir)) {
    if (const auto* l = project::language_of(f)) ++files[l->id];
  }
  for (const auto& [id, n] : files) out.push_back(id);
  std::ranges::stable_sort(out, std::greater{}, [&](const std::string& id) { return files.at(id); });
  return out;
}

Result<void> bring(const fs::path& from, const fs::path& to) {
  std::error_code ec;
  const bool link = fs::is_symlink(from, ec);
  if (!link && fs::is_regular_file(to, ec) && !fs::is_symlink(to, ec)) {
    const auto a = base::read_file(from), b = base::read_file(to);
    if (a && b && *a == *b) return {};  // its time stays, nothing is built again
  }
  fs::create_directories(to.parent_path(), ec);
  fs::remove_all(to, ec);  // it may have been a folder
  if (link) fs::copy_symlink(from, to, ec);
  else fs::copy_file(from, to, ec);
  if (ec) return fail("evidence", "cannot copy " + from.string() + ": " + ec.message());
  return {};
}

// A name in a regular expression of CTest.
std::string literal(std::string_view name) {
  std::string out;
  for (const char c : name) {
    if (std::string_view("^$.[]-*+?|()\\").contains(c)) out += '\\';
    out += c;
  }
  return out;
}

// The cases a program of doctest has.
std::vector<std::string> cases_of(std::string_view listing) {
  std::vector<std::string> out;
  int rules = 0;
  for (const auto& line : base::split(listing, '\n')) {
    if (line.starts_with("=====")) ++rules;
    else if (rules == 1 && !line.starts_with("[doctest]")) out.push_back(line);
  }
  return out;
}

std::string with_coverage(const std::string& flag, std::vector<std::string>& args) {
  for (auto it = args.begin(); it != args.end(); ++it) {
    if (it->starts_with(flag + "=")) {
      auto own = *it + " --coverage";
      args.erase(it);
      return own;
    }
  }
  return flag + "=--coverage";
}

struct One {
  std::string name;
  std::vector<std::string> argv;  // empty: by ctest
  fs::path dir;
  std::string target;             // of the build; "" = everything
  std::vector<std::string> files = {};  // of the project that its command names
};

class Rig final : public IRig {
 public:
  Rig(fs::path root, const project::Config& cfg, const RigOptions& o, bool generated)
      : root_(std::move(root)), cfg_(cfg), o_(o), home_(root_ / ".karkas" / "cache" / "evidence" / o.name), generated_(generated) {
    std::error_code ec;
    fs::create_directories(home_, ec);
    lock_ = std::make_unique<base::FileLock>(home_ / "lock");
    fs::remove_all(home_ / "runs", ec);  // of a run that was killed
    std::vector<fs::path> compiled;
    for (fs::recursive_directory_iterator it(tree(), fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
      if (it->path().filename() == "__pycache__") compiled.push_back(it->path());
    }
    for (const auto& dir : compiled) fs::remove_all(dir, ec);
  }

  [[nodiscard]] fs::path tree() const override { return home_ / "tree"; }

  Result<void> sync() override {
    std::error_code ec;
    listed_.clear();
    // A link may lead out of the copy, to files of the user: what lies behind it is there already and stays as it is.
    auto inside = [this, folder = fs::path(), yes = true](const std::string& f) mutable {
      if (auto in = (tree() / f).parent_path(); in != folder) {
        yes = base::is_within(tree(), in);
        folder = std::move(in);
      }
      return yes;
    };
    const auto now = project_files(root_, cfg_.build_dir);
    const auto listed = home_ / "files.txt";
    if (const auto before = base::read_file(listed)) {
      for (const auto& f : base::split(*before, '\n')) {
        if (!now.contains(f) && inside(f)) fs::remove(tree() / f, ec);
      }
    }
    if (auto w = base::write_file(listed, base::join(std::vector<std::string>(now.begin(), now.end()), "\n")); !w) return std::unexpected(w.error());
    for (const auto& f : now) {
      if (!inside(f)) continue;
      if (auto r = bring(root_ / f, tree() / f); !r) return r;
    }
    fs::create_directories(tree(), ec);
    return {};
  }

  Result<BuildResult> build(const std::vector<std::string>& tests) override {
    auto targets = targets_of(tests);
    stale_ = true;
    if (const auto& own = own_build(); !own.empty()) return by_command(filled(own, "", {}));
    if (by_commands()) return BuildResult{true, false, "", "", "nothing to build", {}, {}, {}};
    if (generated_) {
      const auto schema = project::load_schema(tree());
      if (!schema) return std::unexpected(schema.error());
      if (auto g = edit::write_cmake(*schema); !g) return std::unexpected(g.error());
    }
    BuildOptions b;
    b.source = tree();
    b.build_dir = build_dir();
    b.doctest_include = TestService::doctest_include(root_);
    b.timeout = o_.build_timeout;
    b.targets = std::move(targets);
    for (const auto& a : base::split_ws(cfg_.cmake_args)) b.cmake_args.push_back(a);
    auto c = with_coverage("-DCMAKE_C_FLAGS", b.cmake_args), cxx = with_coverage("-DCMAKE_CXX_FLAGS", b.cmake_args);
    b.cmake_args.push_back(std::move(c));
    b.cmake_args.push_back(std::move(cxx));
    // A cache of objects may give one that writes its counters where it was built first.
    b.cmake_args.emplace_back("-DCMAKE_C_COMPILER_LAUNCHER=");
    b.cmake_args.emplace_back("-DCMAKE_CXX_COMPILER_LAUNCHER=");
    return kk::build::build(b);
  }

  [[nodiscard]] bool compiles() const override { return !by_commands() || !own_build().empty(); }

  Result<std::vector<std::string>> tests() override {
    if (auto r = list(); !r) return std::unexpected(r.error());
    std::vector<std::string> out;
    for (const auto& t : listed_) out.push_back(t.name);
    return out;
  }

  [[nodiscard]] std::vector<std::string> files_of(const std::string& test) override {
    const auto t = known(test);
    return t ? t->files : std::vector<std::string>{};
  }

  Result<TestRan> run(const std::string& test, bool lines, std::chrono::seconds limit) override {
    const auto t = known(test);
    if (!t) return std::unexpected(t.error());
    std::error_code ec;
    const auto counts = home_ / "runs" / std::to_string(++runs_);
    fs::create_directories(counts, ec);
    struct Cleanup {
      const fs::path& dir;
      ~Cleanup() {
        std::error_code ignored;
        fs::remove_all(dir, ignored);
      }
    } cleanup{counts};
    const auto most = limit.count() > 0 ? limit : o_.test_timeout;
    auto o = here();
    o.timeout = most;
    count_into(o, counts);  // each run counts for itself
    const auto report = counts / "lcov.info";
    if (by_commands()) {
      o.argv = base::shell_argv(filled(cfg_.evidence.coverage_command, test, report));
    } else if (!t->argv.empty()) {
      o.argv = t->argv;
      o.cwd = t->dir;
    } else {
      o.argv = {"ctest", "--test-dir", build_dir().string(), "-R", "^" + literal(test) + "$", "--output-on-failure", "--timeout", std::to_string(most.count())};
      o.timeout += std::chrono::seconds(10);
    }
    const auto r = base::run(o);
    if (!r) return std::unexpected(r.error());
    if (t->argv.empty() && !by_commands() && base::contains(r->output, "No tests were found")) return fail("evidence", "ctest does not find the test '" + test + "'");
    TestRan out;
    out.passed = r->ok();
    out.timed_out = r->timed_out || base::contains(r->output, "***Timeout");
    out.output = r->output.size() > kTail ? r->output.substr(r->output.size() - kTail) : r->output;
    if (!lines) return out;
    if (by_commands()) {
      if (const auto text = base::read_file(report)) out.lines = read_lcov(*text, tree());
      return out;
    }
    auto ran = lines_of_run(counts, home_, tree(), build_dir());
    if (!ran) return std::unexpected(ran.error());
    out.lines = std::move(*ran);
    return out;
  }

 private:
  static constexpr std::size_t kTail = 6000;

  [[nodiscard]] fs::path build_dir() const { return home_ / "build"; }
  [[nodiscard]] base::RunOptions here() const {
    base::RunOptions o;
    o.cwd = tree();
    o.no_core = true;  // many a small wrong change crashes
    o.env["PYTHONDONTWRITEBYTECODE"] = "1";  // Python knows a compiled file by the second and the size of its source: a small change is neither
    return o;
  }
  // The counters of a run lie in `counts` under the path of their object file from this copy on. Under its whole path the way to the project
  // would stand in it twice, and on Windows a path ends after 260 characters.
  void count_into(base::RunOptions& o, const fs::path& counts) const {
    o.env["GCOV_PREFIX"] = counts.string();
    std::error_code ec;
    const auto own = fs::canonical(home_, ec);  // the compiler knows this name of it where the project was opened by a link
    o.env["GCOV_PREFIX_STRIP"] = std::to_string(ec ? depth(home_) : std::min(depth(home_), depth(own)));
  }
  // As the compilers count what they leave out: a drive is a level, the "/" at the beginning is none.
  static std::ptrdiff_t depth(const fs::path& folder) {
    const auto p = folder.generic_string() + "/";
    return std::count(p.begin() + 1, p.end(), '/');
  }
  // The project says itself how its tests are listed and run.
  [[nodiscard]] bool by_commands() const { return !cfg_.evidence.list_command.empty() && !cfg_.evidence.coverage_command.empty(); }

  [[nodiscard]] const std::string& own_build() const { return cfg_.evidence.build_command.empty() && by_commands() ? cfg_.build_command : cfg_.evidence.build_command; }

  [[nodiscard]] std::string filled(std::string command, const std::string& test, const fs::path& out) const {
    command = base::replace_all(command, "{build}", shell_quote(build_dir().generic_string()));
    // {out}.db: the quotes end where the name does
    command = base::replace_all(command, "{out}", shell_quote(out.generic_string()));
    return base::replace_all(command, "{test}", shell_quote(test));
  }

  Result<BuildResult> by_command(const std::string& command) const {
    auto o = here();
    o.argv = base::shell_argv(command);
    o.timeout = o_.build_timeout;
    if (!by_commands()) {
      for (const char* flags : {"CFLAGS", "CXXFLAGS", "LDFLAGS"}) o.env[flags] = "--coverage";
    }
    const auto r = base::run(o);
    if (!r) return std::unexpected(r.error());
    BuildResult b;
    b.ok = r->ok();
    b.timed_out = r->timed_out;
    b.log = r->output;
    b.duration = r->duration;
    if (!b.ok) {
      b.summary = compress_build_log(r->output, tree());
      if (b.summary.empty()) b.summary = fmt::format("{} (exit {}): {}", r->timed_out ? "the build timed out" : "the build failed", r->exit_code, command);
      b.errors = build_errors(r->output, tree());
    }
    return b;
  }

  // What has to be built for these tests; everything when one of them is no program of the build.
  std::vector<std::string> targets_of(const std::vector<std::string>& tests) {
    std::set<std::string> out;
    for (const auto& name : tests) {
      const auto t = std::ranges::find(listed_, name, &One::name);
      if (t == listed_.end() || t->target.empty()) return {};
      out.insert(t->target);
    }
    return {out.begin(), out.end()};
  }

  // One that was there before the last build runs as it did: a small wrong change of the code may break the list, and a runner
  // that has to run the tests to list them would run without end.
  Result<One> known(const std::string& test) {
    for (const bool anew : {false, true}) {
      if (auto r = anew ? list() : Result<void>(); !r) return std::unexpected(r.error());
      const std::lock_guard hold(mu_);
      if (const auto t = std::ranges::find(listed_, test, &One::name); t != listed_.end()) return *t;
    }
    return fail("evidence", "no test '" + test + "' was built");
  }

  Result<void> list() {
    const std::lock_guard hold(mu_);
    if (!listed_.empty() && !stale_) return {};
    auto before = std::exchange(listed_, {});
    auto r = list_now();
    if (r) stale_ = false;
    else listed_ = std::move(before);
    return r;
  }

  Result<void> list_now() {
    if (by_commands()) {
      auto o = here();
      o.argv = base::shell_argv(filled(cfg_.evidence.list_command, "", {}));
      const auto r = base::run(o);
      if (!r) return std::unexpected(r.error());
      if (!r->ok()) {
        const auto said = base::trim(r->output);  // the reason stands at its end: a trace of Python begins with the way there
        const auto from = said.size() > 600 ? said.find('\n', said.size() - 600) + 1 : 0;
        return fail("evidence", "[evidence] list_command failed: " + base::truncate_utf8(said.substr(from), 600));
      }
      for (const auto& name : base::split(r->output, '\n')) {
        if (std::ranges::find(listed_, name, &One::name) != listed_.end()) continue;
        listed_.push_back({name, {}, {}, {}});
        note_file(listed_.back().files, name.substr(0, std::min(name.find("::"), name.find(" > "))), tree());  // a test of pytest, of node --test
      }
      return {};
    }
    auto o = here();
    o.argv = {"ctest", "--test-dir", build_dir().string(), "--show-only=json-v1"};
    o.max_output = std::size_t{256} << 20;
    const auto r = base::run(o);
    if (!r) return std::unexpected(r.error());
    const auto start = r->output.find("{\n");
    const auto j = start == std::string::npos ? json() : json::parse(r->output.substr(start), nullptr, false);
    if (!j.is_object() || !j.contains("tests")) return fail("evidence", "ctest does not list the tests: " + base::truncate_utf8(base::trim(r->output), 300) + ". Or " + kHow);
    for (const auto& t : j["tests"]) add(t);
    return {};
  }

  // A word of a command that is a file of the project.
  void note_file(std::vector<std::string>& files, const std::string& word, const fs::path& dir) const {
    const auto path = (dir / word).lexically_normal();
    const auto rel = path.lexically_relative(tree().lexically_normal()).generic_string();
    std::error_code ec;
    if (word.empty() || rel.empty() || rel.starts_with("..") || !fs::is_regular_file(path, ec) || std::ranges::find(files, rel) != files.end()) return;
    files.push_back(rel);
  }

  void add(const json& t) {
    const auto name = t.value("name", std::string());
    if (name.empty() || name.ends_with("_NOT_BUILT") || !t.contains("command") || !t["command"].is_array() || t["command"].empty()) return;
    std::vector<std::string> argv;
    for (const auto& a : t["command"]) argv.push_back(a.is_string() ? a.get<std::string>() : std::string());
    fs::path dir = build_dir();
    if (t.contains("properties")) {
      for (const auto& p : t["properties"]) {
        if (p.value("name", std::string()) == "WORKING_DIRECTORY" && p.contains("value") && p["value"].is_string()) dir = p["value"].get<std::string>();
      }
    }
    const auto rel = fs::path(argv[0]).lexically_normal().lexically_relative(build_dir().lexically_normal()).generic_string();
    const auto target = rel.empty() || rel.starts_with("..") ? std::string() : rel;
    if (!generated_) {
      listed_.push_back({name, {}, {}, target});
      for (const auto& a : argv) note_file(listed_.back().files, a, dir);
      return;
    }
    auto o = here();
    o.argv = argv;  // it says which of its cases are meant
    o.argv.emplace_back("--list-test-cases");
    o.cwd = dir;
    o.timeout = o_.test_timeout;
    count_into(o, home_ / "runs" / "list");
    const auto r = base::run(o);
    for (const auto& c : r ? cases_of(r->output) : std::vector<std::string>()) {
      auto one = argv;
      one.push_back("--test-case=" + base::replace_all(base::replace_all(c, "\\", "\\\\"), ",", "\\,"));
      listed_.push_back({name + ": " + c, std::move(one), dir, target});
    }
  }

  fs::path root_;
  project::Config cfg_;
  RigOptions o_;
  fs::path home_;
  bool generated_;  // Karkas writes the CMakeLists.txt: every test program is one of doctest
  std::unique_ptr<base::FileLock> lock_;
  std::mutex mu_;
  std::vector<One> listed_;
  bool stale_ = false;  // something was built since
  std::atomic<int> runs_ = 0;
};

}  // namespace

Result<std::unique_ptr<IRig>> make_rig(const fs::path& root, const project::Config& cfg, const RigOptions& o) {
  const auto& e = cfg.evidence;
  auto with = cfg;
  bool generated = false;
  std::optional<UsualTests> usual;
  const auto script = [&] { return root / ".karkas" / "cache" / "evidence" / o.name / usual->script; };
  if (e.build_command.empty() && (e.list_command.empty() || e.coverage_command.empty()) && !analysis::has_own_cmake(root)) {
    const auto schema = project::load_schema(root);
    generated = schema && analysis::generates_cmake(*schema) && std::ranges::any_of(schema->blocks, [](const project::Block& b) { return b.has_code(); });
    if (!generated) {
      usual = usual_tests(root, cfg.test_command, languages_of(root, schema ? &*schema : nullptr, cfg.build_dir));
      if (!usual) return fail("evidence", kHow);
      const auto runs = usual->program + " " + shell_quote(script().generic_string());
      with.evidence.list_command = runs + " list" + (usual->args.empty() ? "" : " " + usual->args);
      with.evidence.coverage_command = runs + " run {test} {out}";
    }
  }
  auto rig = std::make_unique<Rig>(root, with, o, generated);
  if (usual) {
    if (auto w = base::write_file(script(), std::string(base::templates::get("evidence/" + usual->script).value_or(""))); !w) return std::unexpected(w.error());
  }
  if (auto s = rig->sync(); !s) return std::unexpected(s.error());
  return rig;
}

std::string why_failed(const TestRan& ran, const fs::path& tree) {
  constexpr std::ptrdiff_t kLines = 12;
  const auto lines = base::split(base::replace_all(ran.output, tree.generic_string() + "/", ""), '\n', false);
  auto first = std::ranges::find_if(lines, [](const std::string& line) {
    const auto s = base::to_lower(line);
    return std::ranges::any_of(std::array{"error", "fail", "assert", "exception", "panic"}, [&](const char* w) { return base::contains(s, w); });
  });
  if (first == lines.end()) first = lines.end() - std::min(std::ssize(lines), kLines + 1);
  // pytest shows the code of the test before the reason, which stands in the lines that begin with E, under the line that failed.
  const auto reason = std::find_if(first, lines.end(), [](const std::string& line) { return line.starts_with("E   "); });
  if (reason != lines.end() && reason - first > 2) first = reason - 2;
  const std::vector<std::string> some(first, first + std::min(kLines, lines.end() - first));
  return (ran.timed_out ? "it did not end in time\n" : "") + std::string(base::trim(base::join(some, "\n")));
}

}  // namespace kk::build
