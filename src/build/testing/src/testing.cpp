#include "kk/build/testing.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iterator>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <spdlog/spdlog.h>

#include "beside.hpp"
#include "commands.hpp"
#include "compile_commands.hpp"
#include "idle_tests.hpp"
#include "own_build.hpp"
#include "own.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/cmake.hpp"
#include "kk/analysis/code_files.hpp"
#include "kk/base/cancel.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/build/runner.hpp"
#include "kk/edit/gen.hpp"
#include "kk/edit/builds.hpp"
#include "kk/edit/init.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/state.hpp"

namespace kk::build {

namespace {

// The behaviour tests a tester wrote in this ticket (ADR 0029), for the project's test command: it gets
// them in KK_TEST_FILES and may run only those, not its whole suite.
std::vector<std::string> ticket_tests(const std::filesystem::path& root, const std::string& test_dir) {
  auto list = base::read_file(root / ".karkas" / "cache" / "ticket_tests.txt");
  if (!list) return {};
  std::vector<std::string> files;
  std::int64_t since = -1;
  for (const auto& l : base::split(*list, '\n')) {
    auto f = std::string(base::trim(l));
    if (f.starts_with('#')) {  // "# T-0001 since=<unix s>": whose list, and from when the test folder's new files count
      if (auto at = f.find("since="); at != std::string::npos) since = std::atoll(f.c_str() + at + 6);
      continue;
    }
    if (!f.empty() && f.find('\'') == std::string::npos) files.push_back(f);
  }
  if (since >= 0 && !test_dir.empty()) {
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(root / test_dir, ec)) {
      if (!e.is_regular_file(ec)) continue;
      auto mt = std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::clock_cast<std::chrono::system_clock>(std::filesystem::last_write_time(e.path(), ec)).time_since_epoch())
                    .count();
      auto rel = base::rel_str(root, e.path());
      if (mt >= since && std::find(files.begin(), files.end(), rel) == files.end() && rel.find('\'') == std::string::npos) {
        files.push_back(rel);
      }
    }
  }
  return files;
}

}  // namespace

namespace fs = std::filesystem;

namespace {

constexpr const char* kNoCommand =
    "not compiled: Karkas writes no build for this code. Set [project] build_command in karkas.toml to the command that builds it";

// Behind the words about a run that hung: what whoever reads them can do (docs/adr/0100).
constexpr const char* kHangs =
    "Nobody knows what it would have said. Look at where it stopped for what waits there: for input, for a lock, for a loop to end. If it only "
    "works for so long without a word, give it more: [limits] silence_s in karkas.toml, in seconds, 0 = no limit\n";

// A build of the project's own, block by block: `broken` where that can be known, and a build that passed without a file of the blocks asked
// for has not shown that they compile. `command` is the project's, "" when Karkas ran its CMake. Returns what a reader has to know besides.
Result<std::string> by_block(TestRun& out, const BuildResult& b, const OwnBuild& own, const fs::path& root, const std::vector<std::string>& blocks,
                             const std::string& command) {
  if (command.empty() && !b.ok && b.failed.empty()) return std::string();  // CMake did not configure: nobody was compiled
  const auto alone = own.compile(blocks, !b.ok);
  if (!alone) return std::unexpected(alone.error());
  if (!alone->cut.empty()) {
    out.cut = alone->cut;
    out.text = fmt::format("the compile check of {} is not finished: {}\n", base::join(blocks, ", "), alone->cut);
    return std::string();
  }
  auto broken = b.ok ? std::set<std::string>{} : own.named(b);
  // What a block outside of the build promises is missing for the CMakeLists.txt, not for the block.
  for (const auto& id : alone->outside) broken.erase(id);
  if (!alone->broken.empty()) {
    broken.insert(alone->broken.begin(), alone->broken.end());
    auto errors = build_errors(alone->log, root);
    if (errors.empty()) errors.push_back(base::join({alone->broken.begin(), alone->broken.end()}, ", ") + ": error: the compiler ended without a word");
    std::erase_if(errors, [&](const std::string& e) { return std::ranges::contains(out.errors, e); });
    out.errors.insert(out.errors.begin(), errors.begin(), errors.end());  // of who is asked about, before those of others
    if (errors.size() > 40) errors.resize(40);
    out.build_summary = base::join(errors, "\n") + (b.ok || errors.empty() ? "" : "\n") + (b.ok ? "" : out.build_summary);
    out.build_ok = false;
  }
  if (!out.build_ok) out.broken.assign(broken.begin(), broken.end());
  std::string note;
  if (!out.build_ok && !alone->ok.empty() && !broken.empty()) {
    std::vector<std::string> fine;
    std::ranges::set_difference(alone->ok, broken, std::back_inserter(fine));
    if (!fine.empty()) note += fmt::format("{} compiles; what fails is in {}\n", base::join(fine, ", "), base::join(out.broken, ", "));
  }
  if (!alone->to_tell.empty()) {
    const bool cmake = own.by_cmake();
    note += fmt::format("NOT IN THE PROGRAM: {} compiles {}. ", cmake ? "no target of the project's CMakeLists.txt" : fmt::format("nothing in the project's build ({})", command),
                        base::join({alone->to_tell.begin(), alone->to_tell.end()}, ", "));
    note += alone->ok.empty() && alone->broken.empty() ? std::string() : std::string("Karkas compiled what was asked for by itself. ");
    note += fmt::format("The program is without this code until {} names its files and the api/ folders they include{}\n", cmake ? "CMakeLists.txt" : "the build",
                        cmake ? ": Karkas writes them in when the block's ticket is done and at karkas test <block> (kk_run_tests), where it can tell the target" : "");
  }
  if (!alone->unknown.empty() && b.ok) {
    note += fmt::format("NOT KNOWN whether the program has {}: the build ({}) does not show which files it compiles. The compile_commands.json it can write tells: "
                        "name it in karkas.toml, [project] compile_commands\n",
                        base::join({alone->unknown.begin(), alone->unknown.end()}, ", "), command.empty() ? "CMake" : command);
  }
  return note;
}

// One build at a time per process (mutex) and per project (flock), 6.4.
std::mutex g_build_mu;

// flock (Windows: LockFileEx), close-on-exec: neither the build's processes nor a program started after the
// build keep it.
using FileLock = base::FileLock;

}  // namespace

TestService::TestService(fs::path root, const project::Config& cfg) : root_(std::move(root)), cfg_(cfg) {}

std::unique_ptr<ITestService> test_service(fs::path root, const project::Config& cfg) {
  return std::make_unique<TestService>(std::move(root), cfg);
}

Patience TestService::patience() const { return {std::chrono::seconds(std::max(0, cfg().silence_s)), [] { return base::cancelled(); }}; }

void TestService::settle_lang() {
  // A build chosen before its file was there: npm without the script it was asked for.
  if (const auto fitted = edit::fit_build(root_); !fitted) {
    spdlog::warn("the build of the project: {}", fitted.error().str());
  } else if (*fitted) {
    if (auto now = project::load_config(root_)) {
      settled_ = cfg();
      settled_->build_command = now->build_command;
      settled_->run_command = now->run_command;
      settled_->test_command = now->test_command;
    }
  }
  auto s = edit::settle_auto_lang(root_);
  if (!s) {
    spdlog::warn("lang auto: {}", s.error().str());
    return;
  }
  if (s->langs.empty()) return;
  spdlog::info("lang auto settled on the code of the blocks: lang {}", base::join(s->langs, " "));
  if (s->build_command.empty() && s->run_command.empty() && s->test_command.empty()) return;
  settled_ = cfg();
  if (settled_->build_command.empty()) settled_->build_command = s->build_command;
  if (settled_->run_command.empty()) settled_->run_command = s->run_command;
  if (settled_->test_command.empty()) settled_->test_command = s->test_command;
}

std::string TestService::doctest_include(const fs::path& project_root) {
#ifdef KK_DOCTEST_INCLUDE_DIR
  const std::string built_with = KK_DOCTEST_INCLUDE_DIR;
#else
  const std::string built_with;
#endif
  fs::path fallback = project_root.empty() ? fs::path{} : project_root / ".karkas" / "cache";
  return doctest_include(built_with, base::data_home() / "karkas", fallback);
}

std::string TestService::doctest_include(const std::string& built_with, const fs::path& data_dir, const fs::path& fallback_dir) {
  std::error_code ec;
  if (!built_with.empty() && fs::is_regular_file(fs::path(built_with) / "doctest" / "doctest.h", ec)) return built_with;
  auto text = base::templates::get("vendor/doctest/doctest.h");
  if (!text) return {};
  auto write_to = [&](const fs::path& dir) -> std::string {
    if (dir.empty()) return {};
    auto file = dir / "doctest" / "doctest.h";
    if (auto have = base::read_file(file); !have || *have != *text) {
      if (auto w = base::write_file(file, *text); !w) return {};
    }
    return dir.generic_string();
  };
  if (!data_dir.empty()) {
    // One folder per doctest version: an older Karkas next to a newer one keeps its own copy.
    static const std::regex version_re(
        R"(#define DOCTEST_VERSION_MAJOR (\d+)\s+#define DOCTEST_VERSION_MINOR (\d+)\s+#define DOCTEST_VERSION_PATCH (\d+))");
    std::string head(text->substr(0, std::min<std::size_t>(text->size(), 16 * 1024)));
    std::smatch m;
    auto dir = data_dir / (std::regex_search(head, m, version_re) ? fmt::format("doctest-{}.{}.{}", m[1].str(), m[2].str(), m[3].str())
                                                                   : std::string("doctest"));
    if (auto got = write_to(dir); !got.empty()) return got;
  }
  // Sandbox / read-only $HOME fallback (BUG-02): unpack into <project>/.karkas/cache/doctest/doctest.h.
  return write_to(fallback_dir);
}

std::string compress_test_output(const std::string& output) {
  static const std::regex ansi("\x1b\\[[0-9;]*m");
  static const std::regex interesting(R"((fail|error|assert|passed|abort|expected|test cases?|tests? ok|^\xe2\x84\xb9 (tests|pass) \d|^test at ))", std::regex::icase);
  static constexpr std::string_view kPassed = "\xe2\x9c\x94 ";  // the check mark of node --test
  static constexpr std::string_view kFailed = "\xe2\x9c\x96 ";  // and its cross: the name of the test need not say it failed
  std::vector<std::string> keep;
  std::vector<std::string> all;
  for (const auto& raw : base::split(std::regex_replace(output, ansi, ""), '\n')) {
    auto t = std::string(base::trim(raw));
    if (t.empty()) continue;
    if (t.starts_with(kPassed)) continue;
    all.push_back(t);
    if (t.starts_with(kFailed) || std::regex_search(t, interesting)) keep.push_back(t);
  }
  std::string out;
  const std::size_t max = 30;
  for (std::size_t i = 0; i < keep.size() && i < max; ++i) out += keep[i] + "\n";
  if (keep.size() > max) out += fmt::format("... {} more lines\n", keep.size() - max);
  // The last lines usually hold the verdict.
  for (std::size_t i = all.size() > 3 ? all.size() - 3 : 0; i < all.size(); ++i) {
    if (std::find(keep.begin(), keep.end(), all[i]) == keep.end()) out += all[i] + "\n";
  }
  return out;
}

namespace {

// A runner that says the name of a failed test alone, and its file further down or by its short name (unittest, go, cargo). By block, as
// failed_tests_by_block has them. One that belongs to no test file: nothing, the answer is about the whole project then.
std::map<std::string, std::set<std::string>> by_section(const std::vector<std::string>& lines, const std::vector<analysis::CodeFile>& files) {
  static const std::regex begins(R"(^(?:(?:FAIL|ERROR): (\S+) \((.*)\)|--- FAIL: (\S+).*|---- (\S+) stdout ----)$)");
  const auto name_of = [](const analysis::CodeFile& f) { return fs::path(f.path).filename().string(); };
  // The only one of the files that fits; nullptr = none, or nobody knows which.
  const auto only = [&](const auto& fits) -> const analysis::CodeFile* {
    const analysis::CodeFile* one = nullptr;
    for (const auto& f : files) {
      if (f.block.empty() || !fits(f)) continue;
      if (one != nullptr) return nullptr;
      one = &f;
    }
    return one;
  };
  std::map<std::string, std::set<std::string>> out;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    std::smatch m;
    if (!std::regex_match(lines[i], m, begins)) continue;
    const bool cargo = m[4].matched;  // its tests stand in the code
    std::string text;
    for (auto k = i + 1; k < lines.size() && !lines[k].starts_with("=====") && !std::regex_match(lines[k], begins); ++k) text += lines[k] + "\n";
    const auto* f = only([&](const analysis::CodeFile& x) { return (cargo || x.role == "test") && base::contains(text, x.path); });
    if (f == nullptr) f = only([&](const analysis::CodeFile& x) { return x.role == "test" && base::contains(text, name_of(x) + ":"); });
    if (f == nullptr && m[2].matched) {
      const auto parts = base::split(m[2].str(), '.');
      f = only([&](const analysis::CodeFile& x) { return x.role == "test" && std::ranges::contains(parts, fs::path(x.path).stem().string()); });
    }
    if (f == nullptr) return {};
    out[f->block].insert("unit: " + name_of(*f) + ": " + (m[1].matched ? m[1] : m[3].matched ? m[3] : m[4]).str());
  }
  return out;
}

}  // namespace

std::vector<BlockTests> failed_tests_by_block(const std::string& output, const std::vector<analysis::CodeFile>& files) {
  static const std::regex ansi("\x1b\\[[0-9;]*m");
  static const std::regex named(R"(^(FAILED|ERROR|FAIL)[ :])");
  static const std::regex fine(R"((^|\s)(PASS|PASSED|ok|\xe2\x9c\x94|\xe2\x9c\x93)(\s|$)|\[ *\d+%\]$)");
  static const std::regex took(R"( \(\d[\d.]*ms\)$)");
  std::vector<std::string> lines;
  for (const auto& l : base::split(std::regex_replace(output, ansi, ""), '\n')) {
    lines.push_back(base::replace_all(std::string(base::trim(l)), "\\", "/"));
  }
  const bool says = std::any_of(lines.begin(), lines.end(), [](const std::string& l) { return std::regex_search(l, named); });
  std::map<std::string, std::set<std::string>> found;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const auto& l = lines[i];
    if (says ? !std::regex_search(l, named) : std::regex_search(l, fine)) continue;
    for (const auto& f : files) {
      if (f.role != "test" || f.block.empty()) continue;
      const auto at = l.find(f.path);
      if (at == std::string::npos) continue;
      const auto file = fs::path(f.path).filename().string();
      std::string name;
      if (const auto rest = l.substr(at + f.path.size()); rest.starts_with("::")) {
        name = rest.substr(2, rest.find(" - ") == std::string::npos ? std::string::npos : rest.find(" - ") - 2);
      } else if (l.starts_with("test at ") && i + 1 < lines.size()) {
        const auto& next = lines[i + 1];
        if (const auto blank = next.find(' '); blank != std::string::npos) name = std::regex_replace(next.substr(blank + 1), took, "");
      }
      auto& of = found[f.block];
      if (name.empty()) {
        if (std::none_of(of.begin(), of.end(), [&](const std::string& t) { return t.starts_with("unit: " + file); })) of.insert("unit: " + file);
      } else {
        of.erase("unit: " + file);
        of.insert("unit: " + file + ": " + name);
      }
    }
  }
  if (found.empty()) found = by_section(lines, files);
  std::vector<BlockTests> out;
  for (const auto& [block, failures] : found) {
    BlockTests t;
    t.block = block;
    t.failures.assign(failures.begin(), failures.end());
    out.push_back(std::move(t));
  }
  return out;
}

Result<TestRun> TestService::compile_check(const std::vector<std::string>& files) {
  if (!analysis::has_own_cmake(root_)) return build_and_test({}, true);
  auto cc = find_compile_commands(root_, cfg_);
  if (!cc) return build_and_test({}, true);
  const auto read = read_compile_commands(*cc);
  if (!read) return build_and_test({}, true);
  const auto& entries = *read;
  TestRun out;
  std::string log;
  std::vector<std::string> checked, missing;
  bool ok = true;
  for (const auto& rel : files) {
    auto it = entries.find(base::normalize(root_ / rel));
    if (it == entries.end()) {
      missing.push_back(rel);
      continue;
    }
    auto r = base::run(patient(syntax_only(it->second.argv), it->second.dir, patience()));
    if (!r) return std::unexpected(r.error());
    if (!r->cut.empty()) {
      out.cut = r->cut;
      out.build_summary = fmt::format("the compile check of {} is not finished: {}", rel, r->cut);
      out.text = out.build_summary + "\n" + (r->hung ? kHangs : "");
      return out;
    }
    log += r->output;
    if (!r->ok()) ok = false;
    checked.push_back(rel);
  }
  if (checked.empty()) return build_and_test({}, true);  // none of them is compiled by the build: build it
  out.build_ok = ok;
  out.ok = ok;
  out.build_warnings = compress_build_warnings(log, root_);
  if (!ok) {
    out.build_summary = compress_build_log(log, root_);
    if (out.build_summary.empty()) out.build_summary = "compile check failed";
    out.text = "build failed (compile check)\n" + out.build_summary + "\n";
  } else {
    out.text = fmt::format("compile check ok: {} (the project's full build and tests run after the last block of the ticket)\n",
                           base::join(checked, " "));
  }
  if (!missing.empty()) out.text += fmt::format("(not compiled by the project's build, not checked: {})\n", base::join(missing, " "));
  return out;
}

Result<BuildResult> TestService::build_program(const base::OutputSink& on_output, const std::function<void()>& on_wait) {
  std::unique_lock mu(g_build_mu, std::try_to_lock);
  if (!mu.owns_lock()) {
    if (on_wait) on_wait();
    mu.lock();
  }
  FileLock lock(root_ / ".karkas" / "build.lock", on_wait);
  settle_lang();
  if (!cfg().build_command.empty()) return build_command(cfg().build_command, root_, patience(), on_output);
  if (!analysis::has_own_cmake(root_)) {
    auto schema = project::load_schema(root_);
    if (!schema) return std::unexpected(schema.error());
    // Without C++ and without a build command there is nothing to build: the program is run_command.
    if (!project::project_has_cpp(schema->project)) return BuildResult{true, false, "", "", "nothing to build", {}};
    if (!analysis::generates_cmake(*schema)) return fail("build", kNoCommand);
    if (auto g = edit::write_cmake(*schema); !g) return std::unexpected(g.error());
  }
  BuildOptions bo;
  bo.source = root_;
  bo.build_dir = root_ / cfg().build_dir;
  bo.doctest_include = doctest_include(root_);
  bo.patience = patience();
  for (const auto& a : base::split(cfg().cmake_args, ' ')) {
    if (!base::trim(a).empty()) bo.cmake_args.emplace_back(base::trim(a));
  }
  bo.on_output = on_output;
  return build(bo);
}

namespace {

// A group has no code and no tests of its own: asked about it, the answer is about the blocks inside (bugs.txt 38).
std::vector<std::string> with_inner(const project::Schema& schema, const std::vector<std::string>& asked) {
  std::vector<std::string> out;
  const auto add = [&](const std::string& id) {
    if (!std::ranges::contains(out, id)) out.push_back(id);
  };
  for (const auto& id : asked) {
    add(id);
    const auto* b = schema.find(id);
    if (b == nullptr || b->has_code()) continue;
    for (const auto& x : schema.blocks) {
      if (x.id != id && project::Schema::is_under(id, x.id)) add(x.id);
    }
  }
  return out;
}

}  // namespace

Result<TestRun> TestService::build_and_test(const std::vector<std::string>& blocks, bool build_only) {
  return check(blocks, build_only ? Span::Build : Span::Blocks);
}

Result<TestRun> TestService::all_tests(const std::vector<std::string>& blocks) { return check(blocks, Span::All); }

Result<TestRun> TestService::check_project() { return check({}, Span::Project); }

Result<TestRun> TestService::check(const std::vector<std::string>& asked, Span span) {
  const bool whole = span == Span::Project;
  std::lock_guard lk(g_build_mu);
  FileLock lock(root_ / ".karkas" / "build.lock");
  settle_lang();
  TestRun out;
  auto schema = project::load_schema(root_);
  if (!schema) return std::unexpected(schema.error());
  // An imported project keeps its own CMakeLists.txt: build it as it is (ADR 0016).
  // A project without C++ (ADR 0051) has nothing Karkas could generate: it builds with its own command.
  const auto langs = project::project_languages(schema->project);
  const bool cpp = std::any_of(langs.begin(), langs.end(), [](const project::Language* l) { return l->id == "cpp"; });
  // Imported code with a build command is built by it, also when blocks of Karkas stand beside it: a CMake made for these alone would not
  // be the program (docs/adr/0121).
  const std::string& own_command = cfg().verify_command.empty() ? cfg().build_command : cfg().verify_command;
  const bool imported = std::ranges::any_of(schema->blocks, [](const project::Block& b) { return b.external(); });
  const bool own = !analysis::generates_cmake(*schema) || (imported && !own_command.empty()), own_cmake = analysis::has_own_cmake(root_);
  const auto blocks = own ? with_inner(*schema, asked) : asked;  // ctest of a generated build knows the groups by their labels
  // Without a build command such a project has no build step (a script language): its tests still run. Code that has to be compiled
  // is not called built.
  const bool no_command = own && !own_cmake && own_command.empty();
  if (!own) {
    if (auto g = edit::write_cmake(*schema); !g) return std::unexpected(g.error());
  }
  auto build_dir = root_ / cfg().build_dir;
  // The check of some blocks builds their targets (and what they link), not the whole project: an error in a block
  // the ticket has not reached yet fails no other block's check (ADR 0083). The project as a whole is built when no
  // block is named, as in the ticket's last check.
  std::vector<std::string> targets;
  if (!own && !blocks.empty()) {
    if (auto cm = base::read_file(root_ / "CMakeLists.txt")) targets = analysis::cmake_targets_of(*schema, *cm, blocks);
  }
  BuildOptions bo;
  bo.source = root_;
  bo.build_dir = build_dir;
  bo.doctest_include = doctest_include(root_);
  bo.patience = patience();
  bo.targets = targets;
  // The project's own CMake, run by Karkas: it can be asked for more than whether it builds.
  const bool own_run = own && own_cmake && own_command.empty();
  bo.keep_going = !own || (own_run && whole);
  if (own_run) bo.cmake_args.emplace_back("-DCMAKE_EXPORT_COMPILE_COMMANDS=ON");  // what it compiles, and how
  for (const auto& a : base::split(cfg().cmake_args, ' ')) {
    if (!base::trim(a).empty()) bo.cmake_args.emplace_back(base::trim(a));
  }
  // With its own build command the project builds itself (its presets, its build tree): a configure
  // by Karkas would start a second, full build next to it (ADR 0027). The quicker verify_command, when
  // there is one, checks the agents' work instead of the release build (ADR 0029).
  auto files = analysis::collect_code_files(*schema);
  const bool no_cpp = !own && all_beside(*schema, files, blocks);  // CMake would build everything: no target is theirs
  auto b = no_cpp ? Result<BuildResult>(BuildResult{true, false, "", "", "nothing to build", {}})
           : no_command ? Result<BuildResult>(BuildResult{!cpp, false, cpp ? kNoCommand : "", "", "", {}})
           : own && !own_command.empty() ? build_command(own_command, root_, patience())
                                         : build(bo);
  if (!b) return std::unexpected(b.error());
  out.build_ok = b->ok;
  out.build_summary = b->summary;
  out.build_warnings = b->warnings;
  out.errors = b->errors;
  if (!b->cut.empty()) {
    out.cut = b->cut;
    out.text = b->summary + "\n" + (b->timed_out ? kHangs : "");
    return out;
  }
  if (!own) {
    std::set<std::string> broken;
    for (const auto& f : b->failed) {
      if (auto id = analysis::block_of_output(*schema, f); !id.empty()) broken.insert(std::move(id));
    }
    out.broken.assign(broken.begin(), broken.end());
  }
  project::StateStore store(root_);
  std::string note;  // what the build does not say of itself
  if (own_run || (own && cpp && !own_command.empty())) {
    Compiled compiled;
    if (own_run) {
      compiled = compiled_in(build_dir);
    } else {
      std::vector<std::string> sources;
      bool tests = false;
      for (const auto& f : files) {
        const auto* lang = project::language_of(f.path);
        if (f.role == "mock" || lang == nullptr || lang->id != "cpp" || project::is_interface_file(f.path)) continue;
        sources.push_back(f.path);
        tests = tests || f.role == "test";
      }
      // Of a build that passed only blocks beside the imported code can be missing.
      const auto beside = [&](const analysis::CodeFile& f) {
        const auto* of = schema->find(f.block);
        return of != nullptr && !of->external() && f.role == "impl";
      };
      const bool may_miss = !b->ok || std::ranges::any_of(files, beside);
      if (may_miss || tests) compiled = compiled_by(root_, cfg(), own_command, *b, sources, patience());
      out.tests_left_out = left_out(root_, cfg(), compiled, files);
      if (!may_miss) compiled = {};
    }
    if (own_run) out.tests_left_out = left_out(root_, cfg(), compiled, files);
    const auto told = by_block(out, *b, OwnBuild(*schema, files, std::move(compiled), patience()), root_, blocks, own_run ? std::string() : own_command);
    if (!told) return std::unexpected(told.error());
    note = *told;
    if (!out.cut.empty()) return out;
  }
  if (!out.build_ok) {
    out.text = "build failed\n" + out.build_summary + "\n" + note;
    std::vector<project::TestResult> rec;
    for (const auto& id : whole ? out.broken : blocks) {
      const auto* blk = schema->find(id);
      if (blk == nullptr || !blk->has_code()) continue;
      if (own && !out.broken.empty() && !std::ranges::contains(out.broken, id)) continue;  // it compiles, others do not
      if (!own && all_beside(*schema, files, {id})) continue;  // nothing of it was built
      project::TestResult r;
      r.block = id;
      r.code_hash = analysis::block_test_hash(*schema, files, id);
      r.build_failed = true;
      r.failures = base::split(out.build_summary, '\n');
      if (r.failures.size() > 10) r.failures.resize(10);
      r.ts = base::unix_now();
      rec.push_back(std::move(r));
    }
    if (!rec.empty()) (void)store.record_tests(rec);
    // The whole project goes on with the tests of what was built; without a block to name nothing was.
    if (!whole || own || out.broken.empty()) return out;
  }
  if (span == Span::Build) {
    out.ok = out.untested = true;
    out.text = "build ok\n" + note;
    return out;
  }
  if (own && !own_cmake && cfg().test_command.empty() && (span != Span::Blocks || cfg().test_block_command.empty())) {
    out.ok = out.untested = true;
    out.text = fmt::format("build ok; no tests: a project in {} runs its tests with [test] command in karkas.toml\n",
                           schema->project.lang.value) +
               note;
    return out;
  }
  if (own) {
    auto run = own_tests(std::move(out), *schema, files, blocks, span, base::join(asked, ", "));
    if (run && !note.empty()) run->text.insert(std::min(run->text.size(), run->text.find('\n') + 1), note);  // behind the verdict, before a long output
    return run;
  }
  TestOptions to;
  to.source = root_;
  to.build_dir = build_dir;
  to.blocks = blocks;
  to.patience = patience();
  if (probes_) {
    to.probe_dir = root_ / ".karkas" / "probes";
    to.probe_run = fmt::format("test-{}", base::unix_now());
  }
  auto t = no_cpp ? Result<TestSummary>(TestSummary{.ok = true, .blocks = {}, .text = {}, .log = {}, .cut = {}}) : test(to);
  if (!t) return std::unexpected(t.error());
  auto others = t->cut.empty() ? tests_beside(*schema, cfg(), files, blocks, patience()) : Result<BesideTests>(BesideTests{});
  if (!others) return std::unexpected(others.error());
  const bool left_out = !others->unknown.empty() || !others->skipped.empty();
  join_tests(t->blocks, others->blocks);
  for (const auto& id : others->unknown) out.not_tested[id] = "nobody knows how its tests run: [test] command in karkas.toml can say it";
  for (const auto& id : others->skipped) out.not_tested[id] = "all its tests are skipped";
  if (!others->blocks.empty() || left_out) {
    if (t->blocks.empty()) t->text.clear();  // "none found" was said of C++ alone
    else t->text = summarize(t->blocks) + others->log;
    if (!others->unknown.empty()) {
      t->text += fmt::format("NOT TESTED: {}. Nobody knows how their tests run: [test] command in karkas.toml can say it\n", base::join(others->unknown, ", "));
    }
    if (!others->skipped.empty()) t->text += fmt::format("NOT TESTED: {}. All their tests are skipped\n", base::join(others->skipped, ", "));
  } else if (no_cpp) {
    t->text = "tests none found\n";
  }
  t->ok = t->ok && others->ok();
  if (t->cut.empty()) t->cut = others->cut;
  out.blocks = t->blocks;
  out.untested = t->ok && t->blocks.empty() && (no_cpp || left_out);
  out.cut = t->cut;
  out.alone = !blocks.empty();
  // The program of a broken block is an old one or none: its results say nothing.
  std::erase_if(out.blocks, [&](const BlockTests& bt) { return std::find(out.broken.begin(), out.broken.end(), bt.block) != out.broken.end(); });
  out.ok = out.build_ok && t->ok;
  out.text = out.build_ok ? t->text : out.text + (out.blocks.empty() ? std::string() : summarize(out.blocks));
  if (!out.cut.empty()) return out;  // not recorded: some tests of the last block may not have run
  std::vector<project::TestResult> rec;
  for (const auto& bt : out.blocks) {
    project::TestResult r;
    r.block = bt.block;
    r.code_hash = analysis::block_test_hash(*schema, files, bt.block);
    r.contract = {bt.contract.pass, bt.contract.total};
    r.unit = {bt.unit.pass, bt.unit.total};
    r.integration = {bt.integration.pass, bt.integration.total};
    r.build_failed = bt.build_failed;
    r.failures = bt.failures;
    r.ts = base::unix_now();
    rec.push_back(std::move(r));
  }
  if (!rec.empty()) {
    if (auto w = store.record_tests(rec); !w) return std::unexpected(w.error());
  }
  return out;
}

Result<TestRun> TestService::own_tests(TestRun out, const project::Schema& schema, const std::vector<analysis::CodeFile>& files,
                                       const std::vector<std::string>& blocks, Span span, const std::string& asked) {
  OwnTests own(schema, cfg(), files, patience());
  const auto ticket = ticket_tests(root_, cfg().test_dir);
  const auto few = span == Span::Blocks && !blocks.empty() ? own.alone(blocks, ticket) : std::nullopt;
  out.alone = few.has_value();
  if (few && few->empty()) {
    out.ok = out.untested = true;
    out.text = fmt::format("tests none found of {}: nothing ran\n", asked);
    return out;
  }
  std::map<std::string, std::string> env;
  // In the environment and not in the command: cmd.exe has no export (ADR 0074).
  if (!cfg().test_command.empty() && !ticket.empty()) env["KK_TEST_FILES"] = base::join(ticket, " ");
  if (probes_) {
    std::error_code ec;
    auto pdir = root_ / ".karkas" / "probes";
    fs::create_directories(pdir, ec);
    env["KARKAS_PROBE_DIR"] = pdir.string();
    env["KARKAS_PROBE_RUN"] = fmt::format("test-{}", base::unix_now());
  }
  std::string output, instead;
  std::vector<std::string> ran;
  std::optional<int> bad;  // the exit code of the first call that failed
  bool hung = false, left_out = true;  // left_out: each call says that it left every test out
  for (const auto& call : few ? *few : std::vector{own.all()}) {
    auto ro = patient(call.argv, root_, patience());
    ro.env = env;
    if (cfg().test_command.empty()) modules_from_root(root_, call.shown, ro.env);  // a command of the project means what it says
    auto r = base::run(ro);
    if (!r) return std::unexpected(r.error());
    if (no_pytest(call.shown, *r)) {
      if (const auto plain = without_pytest(root_, call.shown); !plain.empty()) {
        ro.argv = base::shell_argv(plain);
        r = base::run(ro);
        if (!r) return std::unexpected(r.error());
        if (ended_early(*r)) {
          r->exit_code = 1;
          r->output += fmt::format("\n{} ended before its tests were done: one of them ends the program\n", call.shown);
        }
        instead = "pytest is not installed: Karkas ran the plain tests itself; one that takes fixtures or parameters, or imports pytest, needs it: pip install pytest\n";
      }
    }
    ran.push_back(call.shown);
    output += r->output;
    left_out = left_out && all_skipped(root_, call.shown, *r);
    if (!r->ok() && !bad) bad = r->exit_code;
    hung = hung || r->hung;
    if (out.cut = r->cut; !out.cut.empty()) break;
  }
  // ctest without a test ends well: "ok" was read as "tested" (bugs.txt 32).
  if (!few && !bad && out.cut.empty() && base::contains(output, "No tests were found")) {
    out.ok = out.untested = true;
    out.text = (cfg().test_command.empty() ? std::string("build ok; ctest found no tests: set [test] command in karkas.toml to the command that runs this "
                                                         "project's tests\n")
                                           : fmt::format("build ok; NOTHING WAS TESTED: {} found no tests\n", base::join(ran, "; "))) +
               "Only the compiler has looked at this code: say so where you report, and name what it does not do yet\n";
    return out;
  }
  if (left_out && !bad && out.cut.empty()) {
    for (const auto& f : files) {
      const bool asked_for = !few || std::ranges::any_of(blocks, [&](const std::string& b) { return project::Schema::is_under(b, f.block); });
      if (f.role == "test" && asked_for && schema.find(f.block) != nullptr) out.not_tested[f.block] = "all its tests are skipped";
    }
    out.ok = out.untested = true;
    out.text = fmt::format("build ok; NOTHING WAS TESTED: {} left every test out\n", base::join(ran, "; ")) + instead + compress_test_output(output);
    return out;
  }
  out.ok = !bad;
  std::string verdict = out.ok ? "ok" : !out.cut.empty() ? "NOT FINISHED: " + out.cut : fmt::format("FAILED (exit {})", *bad);
  std::string elsewhere = hung ? kHangs : "";
  const bool flat = project::flat_blocks(schema.project);
  if (!out.ok && out.cut.empty()) out.blocks = flat ? failed_tests_by_block(output, files) : own.failed(output);
  if (!out.blocks.empty() && flat && !blocks.empty()) {
    // Asked about some blocks, the answer is about them, as with the programs of C++ blocks (docs/adr/0092): a test of the whole program
    // in the entry block fails until the last block of a change is done, and the block before it is not at fault.
    const bool mine = std::ranges::any_of(out.blocks, [&](const BlockTests& t) { return std::ranges::contains(blocks, t.block); });
    if (!mine) {
      std::vector<std::string> names;
      for (const auto& t : out.blocks) names.push_back(t.block + " (" + base::join(t.failures, "; ") + ")");
      out.ok = true;
      verdict = fmt::format("the tests of {} pass, others fail", asked);
      elsewhere = "failed, of other blocks: " + base::join(names, ", ") +
                  ". If your change broke what they check, correct yours; what waits for the other blocks of this work is not yours.\n";
    }
  }
  out.text = fmt::format("build ok; tests ({}): {}\n", base::join(ran, "; "), verdict) + instead + elsewhere + compress_test_output(output);
  // Which tests those are: the command runs them all, and its output names none that passed.
  std::map<std::string, std::vector<std::string>> of;
  for (const auto& f : files) {
    if (f.role == "test") of[f.block].push_back(fs::path(f.path).filename().string());
  }
  std::vector<std::string> parts;
  for (const auto& [id, names] : of) {
    if (blocks.empty()) parts.push_back(fmt::format("{} {}", id.empty() ? "the project" : id, names.size()));
    else if (std::find(blocks.begin(), blocks.end(), id) != blocks.end()) parts.push_back(id + ": " + base::join(names, ", "));
  }
  if (!parts.empty()) out.text += (blocks.empty() ? "test files by block: " : "test files of ") + base::join(parts, blocks.empty() ? ", " : "; ") + "\n";
  if (few) {
    out.text += fmt::format("(only the tests of {} ran)\n", asked);
  } else if (!blocks.empty()) {
    out.text += "(the project's own tests run as a whole, not per block";
    if (span == Span::Blocks && cfg().test_block_command.empty()) out.text += "; [test] block_command in karkas.toml can name the command for one block";
    out.text += ")\n";
  }
  return out;
}

RegressionPlan regression_plan(const project::Schema& schema, const std::vector<std::string>& dependents,
                               const std::string& block, bool api_changed) {
  RegressionPlan p;
  std::set<std::string> labels = {block};
  for (const auto& a : schema.ancestors(block)) labels.insert(a);
  if (api_changed) {
    for (const auto& d : dependents) {
      labels.insert(d);
      for (const auto& a : schema.ancestors(d)) labels.insert(a);
      p.needs_review.push_back(d);
    }
  }
  p.labels.assign(labels.begin(), labels.end());
  return p;
}

}  // namespace kk::build
