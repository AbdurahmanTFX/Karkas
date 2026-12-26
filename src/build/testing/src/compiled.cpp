#include "compiled.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <regex>
#include <string_view>
#include <system_error>
#include <utility>

#include "commands.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/process.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/project_files.hpp"

namespace kk::build {

namespace {

// One program with its words, and where it starts.
struct Call {
  fs::path dir;
  std::map<std::string, std::string> env;
  std::vector<std::string> argv;
};

bool is_source(const fs::path& p) {
  const auto* lang = project::language_of(p);
  return lang != nullptr && lang->id == "cpp" && !project::is_interface_file(p);
}

// `pkg-config --cflags raylib` gives options, whichever they are: no file is hidden in it.
constexpr const char* kFlags = "-flags-only-the-shell-knows";
std::string with_known_words(const std::string& line) {
  static const std::regex flags(R"(\$\([^()]*(config\b|pkgconf)[^()]*\)|`[^`]*(config\b|pkgconf)[^`]*`)");
  return std::regex_replace(line, flags, kFlags);
}

bool only_a_shell_knows(std::string_view word) { return word.find_first_of("$`") != std::string_view::npos; }

// The programs of a line, one behind the other: "cd build && make -j4; ./game" -> make in build, ./game in build.
std::vector<Call> calls_of(const std::string& line, fs::path& dir) {
  std::vector<std::string> parts(1);
  char quote = 0;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (c == '\\' && i + 1 < line.size() && quote != '\'') {
      parts.back() += c;
      parts.back() += line[++i];
      continue;
    }
    if (quote != 0) {
      if (c == quote) quote = 0;
    } else if (c == '"' || c == '\'') {
      quote = c;
    } else if (c == ';' || c == '|' || (c == '&' && (i == 0 || line[i - 1] != '>'))) {
      if (!parts.back().empty()) parts.emplace_back();
      continue;
    }
    parts.back() += c;
  }
  static const std::regex sets(R"(^([A-Za-z_]\w*)=(.*)$)");
  static const std::set<std::string, std::less<>> before = {"ccache", "sccache", "distcc", "time", "env", "nice", "exec", "+", "command"};
  std::vector<Call> out;
  for (const auto& part : parts) {
    Call call{dir, {}, {}};
    for (auto& w : split_words(part)) {
      std::smatch m;
      if (call.argv.empty() && std::regex_match(w, m, sets)) call.env[m[1]] = m[2];
      else if (!call.argv.empty() || !before.contains(program_of(w))) call.argv.push_back(std::move(w));
    }
    if (call.argv.size() == 2 && call.argv[0] == "cd") dir = (dir / call.argv[1]).lexically_normal();
    else if (!call.argv.empty()) out.push_back(std::move(call));
  }
  return out;
}

bool is_compiler(const std::string& program) {
  static const std::regex name(R"(^(\w[\w.]*-)*(c\+\+|g\+\+|gcc|cc|clang\+\+|clang|c99|c11|em\+\+|emcc|icpx|icx|cl|clang-cl)(-\d[\d.]*)?$)");
  return std::regex_match(program, name);
}

// "src/*.cpp" -> the files it stands for.
std::vector<std::string> meant_by(const fs::path& dir, const std::string& word) {
  if (word.find_first_of("*?") == std::string::npos) return {word};
  const fs::path p(word);
  std::string pattern;
  for (const char c : p.filename().string()) {
    if (c == '*') pattern += ".*";
    else if (c == '?') pattern += '.';
    else if (std::string_view(".+()[]{}^$|\\").find(c) != std::string_view::npos) pattern += std::string("\\") + c;
    else pattern += c;
  }
  const std::regex fits(pattern);
  std::vector<std::string> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(dir / p.parent_path(), ec)) {
    if (std::regex_match(e.path().filename().string(), fits)) out.push_back((p.parent_path() / e.path().filename()).generic_string());
  }
  std::ranges::sort(out);
  return out;
}

// A compiler is called with several files; each gets a command of its own, without the others and without what is for the linker.
void add_call(const Call& call, CompilerCalls& out) {
  static const std::set<std::string, std::less<>> with_value = {"-MF", "-MT", "-MQ", "-include", "-imacros", "-I", "-D", "-U", "-x", "-isystem", "-iquote", "-idirafter",
                                                                "-arch", "-target", "-isysroot", "--sysroot", "-Xclang"};
  static const std::set<std::string, std::less<>> linked = {".o", ".obj", ".a", ".so", ".lib", ".dylib", ".dll", ".rc", ".res"};
  std::vector<std::string> options = {call.argv[0]}, files;
  bool plain = program_of(call.argv[0]) != "cl" && program_of(call.argv[0]) != "clang-cl";
  for (std::size_t i = 1; i < call.argv.size(); ++i) {
    const auto& w = call.argv[i];
    if (w.find_first_of("<>") != std::string::npos) break;  // where its words go
    if (only_a_shell_knows(w) || w.starts_with("@")) plain = out.whole = false;
    if (w == kFlags) plain = false;
    if (w == "-o" || w == "-L" || w == "-l" || w == "-framework") {
      ++i;
    } else if (w.starts_with("-")) {
      if (w.starts_with("-l") || w.starts_with("-L") || w.starts_with("-Wl,")) continue;
      options.push_back(w);
      if (with_value.contains(w) && i + 1 < call.argv.size()) options.push_back(call.argv[++i]);
    } else if (is_source(w)) {
      for (auto& f : meant_by(call.dir, w)) files.push_back(std::move(f));
    } else if (!linked.contains(fs::path(w).extension().string())) {
      options.push_back(w);
    }
  }
  for (const auto& f : files) {
    if (only_a_shell_knows(f)) continue;
    CompileCommand one{call.dir, {}};
    if (plain) {
      one.argv = options;
      one.argv.push_back(f);
    }
    out.commands.insert_or_assign(base::normalize(call.dir / f), std::move(one));
  }
}

// The files of the project's own build description: a build tree from before the last change of one of them says what was.
fs::file_time_type described(const fs::path& root, const std::vector<std::string>& sources) {
  std::set<fs::path> dirs = {root};
  for (const auto& s : sources) {
    for (auto d = (root / s).parent_path(); d != root && d.has_relative_path(); d = d.parent_path()) {
      if (!dirs.insert(d).second) break;
    }
  }
  auto last = fs::file_time_type::min();
  for (const auto& d : dirs) {
    for (const char* name : {"CMakeLists.txt", "meson.build"}) {
      std::error_code ec;
      if (const auto at = fs::last_write_time(d / name, ec); !ec) last = std::max(last, at);
    }
  }
  return last;
}

bool is_tree(const fs::path& d) {
  std::error_code ec;
  return fs::exists(d / "compile_commands.json", ec) || fs::exists(d / "build.ninja", ec) || fs::exists(d / "CMakeCache.txt", ec);
}

// The build trees of the project: the root, the folders in it, and two levels more in those named as such trees are (out/build/x64-debug).
std::vector<fs::path> build_trees(const fs::path& root, const project::Config& cfg) {
  std::vector<fs::path> out;
  const auto add = [&](const fs::path& d) {
    if (is_tree(d) && !std::ranges::contains(out, d)) out.push_back(d);
  };
  add(root);
  add(root / cfg.build_dir);
  const auto below = [&](const auto& self, const fs::path& dir, int depth) -> void {
    std::vector<fs::path> dirs;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
      const auto name = e.path().filename().string();
      if (e.is_directory(ec) && !name.starts_with(".") && !project::is_foreign_dir(name)) dirs.push_back(e.path());
    }
    std::ranges::sort(dirs);
    for (const auto& d : dirs) {
      add(d);
      const auto name = d.filename().string();
      if (depth > 1 || name.starts_with("build") || name.starts_with("cmake-build") || name == "out" || name == "_build") {
        if (depth < 3) self(self, d, depth + 1);
      }
    }
  };
  below(below, root, 1);
  if (!cfg.build_dir.empty()) below(below, root / cfg.build_dir, 2);
  return out;
}

// The tree a call works in, when it says so: `cmake --build out`, `ninja -C out`, `make -C out`, or after `cd out`.
std::optional<fs::path> named_tree(const Call& call) {
  const auto program = program_of(call.argv[0]);
  const std::string_view option = program == "cmake" ? "--build" : "-C";
  if (program != "cmake" && program != "ninja" && program != "meson" && program != "make" && program != "gmake" && program != "mingw32-make") return std::nullopt;
  for (std::size_t i = 1; i + 1 < call.argv.size(); ++i) {
    if (call.argv[i] == option && !call.argv[i + 1].starts_with("-")) return (call.dir / call.argv[i + 1]).lexically_normal();
  }
  return program == "cmake" || program == "meson" ? std::nullopt : std::optional(call.dir);
}

bool is_make(const Call& call) {
  const auto p = program_of(call.argv[0]);
  return p == "make" || p == "gmake" || p == "mingw32-make";
}

std::string quick_run(std::vector<std::string> argv, const fs::path& dir, const std::map<std::string, std::string>& env, const Patience& patience) {
  auto o = patient(std::move(argv), dir, patience);
  o.timeout = std::chrono::minutes(1);  // it only answers a question
  o.env = env;
  o.max_output = 64u << 20;
  const auto r = base::run(o);
  return r && r->ok() ? r->output : std::string();
}

// make runs a line with $(MAKE), or behind a +, also when it is only asked what it would do. One that does nothing but call make is what is
// wanted; "rm -rf out && $(MAKE)" would delete what was just built.
enum class Asked { Harms, OfPart, OfAll };  // of part: other makes do the rest, and are not told what changed
Asked asked_make(const fs::path& root, const fs::path& dir) {
  auto says = Asked::OfAll;
  static const std::regex plain(R"(^(cd [^;&|]+(&&|;)\s*)?([A-Za-z_]\w*=\S*\s+)*\$[({]MAKE[)}][^;&|`<>]*$)");
  const auto fine = [&](const fs::path& file) {
    const auto text = base::read_file(file).value_or("");
    for (std::size_t from = 0; from < text.size();) {
      const auto to = std::min(text.find('\n', from), text.size());
      std::string line = text.substr(from, to - from);
      const bool recipe = line.starts_with("\t");
      from = to + 1;
      while (line.ends_with("\\") && from < text.size()) {
        const auto end = std::min(text.find('\n', from), text.size());
        line.pop_back();
        line += " " + std::string(base::trim(text.substr(from, end - from)));
        from = end + 1;
      }
      if (!recipe) continue;
      std::string_view t = base::trim(line);
      bool always = false;
      while (!t.empty() && std::string_view("@+-").find(t.front()) != std::string_view::npos) {
        always = always || t.front() == '+';
        t = base::trim(t.substr(1));
      }
      if (!always && !base::contains(t, "$(MAKE)") && !base::contains(t, "${MAKE}")) continue;
      if (!std::regex_match(std::string(t), plain)) return false;
      says = Asked::OfPart;
    }
    return true;
  };
  std::error_code ec;
  const auto is_makefile = [](const fs::path& p) {
    const auto name = base::to_lower(p.filename().string());
    return name == "makefile" || name == "gnumakefile" || name.ends_with(".mk") || name.ends_with(".mak") || name.starts_with("makefile.");
  };
  for (const auto& e : fs::directory_iterator(dir, ec)) {
    if (is_makefile(e.path()) && !fine(e.path())) return Asked::Harms;
  }
  for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    if (ec) return Asked::Harms;
    const auto name = it->path().filename().string();
    if (it->is_directory(ec)) {
      if (name.starts_with(".") || name == "node_modules" || fs::exists(it->path() / "CMakeCache.txt", ec)) it.disable_recursion_pending();
    } else if (is_makefile(it->path()) && !fine(it->path())) {
      return Asked::Harms;
    }
  }
  return says;
}

// What make would do if each source had just been changed: its compiler calls, one for every file it compiles by itself. Those a make below
// it compiles are not among them, and then it is not the whole.
CompilerCalls make_would(const fs::path& root, const Call& call, const fs::path& tree, const std::vector<std::string>& sources, const Patience& patience) {
  if (std::ranges::any_of(call.argv, [](const std::string& w) { return only_a_shell_knows(w) || w.find_first_of("*<>") != std::string::npos; })) return {};
  const auto asked = asked_make(root, tree);
  if (asked == Asked::Harms) return {};
  auto argv = call.argv;
  argv.emplace_back("-n");
  for (const auto& s : sources) {
    argv.insert(argv.end(), {"-W", fs::path(root / s).lexically_relative(tree).generic_string(), "-W", (root / s).generic_string()});
  }
  auto out = compiler_calls(quick_run(std::move(argv), call.dir, call.env, patience), tree);
  if (asked == Asked::OfPart) out.whole = false;
  return out;
}

// The sources of which there is an object file no older than they are: "house.o", "house.cpp.o", "game-house.o" of house.cpp.
std::set<std::string> with_objects(const fs::path& root, const std::vector<std::string>& sources) {
  std::map<std::string, fs::file_time_type> found;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; it != end; it.increment(ec)) {
    if (ec) break;
    const auto name = it->path().filename().string();
    if (it->is_directory(ec)) {
      if (name == ".git" || name == ".karkas" || name == "node_modules") it.disable_recursion_pending();
      continue;
    }
    const auto ext = it->path().extension().string();
    if (ext != ".o" && ext != ".obj" && ext != ".lo") continue;
    const auto at = it->last_write_time(ec);
    auto& newest = found.try_emplace(it->path().stem().string(), at).first->second;
    newest = std::max(newest, at);
  }
  std::set<std::string> out;
  for (const auto& s : sources) {
    const auto file = fs::path(s).filename().string(), stem = fs::path(s).stem().string();
    const auto written = fs::last_write_time(root / s, ec);
    for (const auto& [name, at] : found) {
      if (at < written) continue;
      if (name == file || name == stem || name.ends_with("-" + stem) || name.ends_with("_" + file) || name.ends_with("-" + file)) {
        out.insert(s);
        break;
      }
    }
  }
  return out;
}

// The shell script a call starts: sh build.sh, ./build.sh.
std::string script_of(const fs::path& root, const Call& call) {
  static const std::set<std::string, std::less<>> shells = {"sh", "bash", "dash", "zsh"};
  const bool by_shell = shells.contains(program_of(call.argv[0]));
  if (by_shell && (call.argv.size() < 2 || call.argv[1].starts_with("-"))) return {};
  const auto file = call.dir / call.argv[by_shell ? 1 : 0];
  std::error_code ec;
  if (!fs::is_regular_file(file, ec) || fs::file_size(file, ec) > 64u << 10) return {};
  if (base::rel_str(root, file).starts_with("..")) return {};
  auto text = base::read_file(file).value_or("");
  return by_shell || (text.starts_with("#!") && base::contains(text.substr(0, text.find('\n')), "sh")) ? text : std::string();
}

}  // namespace

CompilerCalls compiler_calls(const std::string& text, fs::path dir) {
  static const std::regex moves(R"(^\S*make\S*: (Entering|Leaving) directory [`'"](.+)['"]$)");
  static const std::set<std::string, std::less<>> compiles_nothing = {"mkdir", "cp", "mv", "rm", "ln", "echo", "printf", "touch", "strip", "ar", "ranlib", "set", "true",
                                                                      ":",     "exit", "cat", "install", "chmod", "test", "[", "pushd", "popd", "git"};
  CompilerCalls out;
  std::vector<fs::path> dirs;
  for (std::size_t from = 0; from < text.size();) {
    std::string line;
    for (bool more = true; more && from < text.size();) {
      const auto to = std::min(text.find('\n', from), text.size());
      auto part = std::string(base::trim(text.substr(from, to - from)));
      from = to + 1;
      more = part.ends_with("\\");
      if (more) part.pop_back();
      line += (line.empty() ? "" : " ") + part;
    }
    if (line.empty() || line.starts_with("#")) continue;
    std::smatch m;
    if (std::regex_match(line, m, moves)) {
      if (m[1] == "Entering") {
        dirs.push_back(dir);
        dir = m[2].str();
      } else if (!dirs.empty()) {
        dir = dirs.back();
        dirs.pop_back();
      }
      continue;
    }
    for (const auto& call : calls_of(with_known_words(line), dir)) {
      const auto program = program_of(call.argv[0]);
      if (is_compiler(program)) add_call(call, out);
      else if (!compiles_nothing.contains(program)) out.whole = false;
    }
  }
  return out;
}

Compiled compiled_in(const fs::path& tree) {
  Compiled out;
  out.tree = tree;
  out.cmake = true;
  if (auto read = read_compile_commands(tree / "compile_commands.json")) {
    out.commands = std::move(*read);
    out.all = true;
  }
  return out;
}

Compiled compiled_by(const fs::path& root, const project::Config& cfg, const std::string& command, const BuildResult& build,
                     const std::vector<std::string>& sources, const Patience& patience) {
  Compiled out;
  auto dir = root;
  const auto calls = calls_of(command, dir);
  const auto names_a_source = [&](const CompileCommands& commands) {
    return std::ranges::any_of(sources, [&](const std::string& s) { return commands.contains(base::normalize(root / s)); });
  };
  const auto take = [&](CompileCommands more) {
    for (auto& [file, how] : more) {
      auto& mine = out.commands[file];
      if (mine.argv.empty()) mine = std::move(how);
    }
  };
  std::error_code ec;
  // make and a compiler are asked themselves: a build tree beside them may be of another build.
  std::vector<fs::path> trees;
  for (const auto& call : calls) {
    const auto tree = named_tree(call);
    if (tree && is_tree(*tree)) trees.push_back(*tree);
    if (!is_make(call) || !tree || fs::exists(*tree / "CMakeCache.txt", ec)) continue;
    auto would = make_would(root, call, *tree, sources, patience);
    out.all = out.all || (would.whole && names_a_source(would.commands));
    take(std::move(would.commands));
  }
  if (auto direct = compiler_calls(command, root); names_a_source(direct.commands)) {
    out.all = out.all || direct.whole;
    take(std::move(direct.commands));
  }
  for (const auto& call : calls) {
    if (const auto script = script_of(root, call); !script.empty()) {
      auto inside = compiler_calls(script, root);
      out.all = out.all || (calls.size() == 1 && inside.whole && names_a_source(inside.commands));
      take(std::move(inside.commands));
    }
  }
  const bool asked = names_a_source(out.commands);
  if (!asked || !trees.empty() || !cfg.compile_commands.empty()) {
    if (trees.empty()) trees = build_trees(root, cfg);
    if (!cfg.compile_commands.empty()) trees.insert(trees.begin(), (root / cfg.compile_commands).parent_path());
    const auto changed = described(root, sources);
    for (const auto& tree : trees) {
      // A tree lists every file there is of the build when the program that made it did so.
      const auto real = fs::weakly_canonical(tree / "compile_commands.json", ec).parent_path();
      const bool generated = fs::exists(real / "CMakeCache.txt", ec) || fs::exists(real / "meson-private", ec) || fs::exists(real / "build.ninja", ec);
      out.cmake = out.cmake || fs::exists(real / "CMakeCache.txt", ec) || fs::exists(tree / "CMakeCache.txt", ec);
      const auto list = fs::exists(tree / "compile_commands.json", ec) ? tree / "compile_commands.json" : tree / "build.ninja";
      const auto made = fs::last_write_time(list, ec);
      if (ec || (generated && made < changed)) continue;
      auto read = read_compile_commands(tree / "compile_commands.json");
      if (!read && fs::exists(tree / "build.ninja", ec)) read = parse_compile_commands(quick_run({"ninja", "-t", "compdb"}, tree, {}, patience));
      if (!read || !names_a_source(*read)) continue;
      if (out.tree.empty()) out.tree = real;
      out.all = out.all || generated;
      take(std::move(*read));
    }
  }
  if (out.all) return out;
  take(compiler_calls(build.log, root).commands);  // of what it compiled this time
  if (!build.ok) return out;                       // what is not there may only not have been reached
  out.objects = with_objects(root, sources);
  out.all = !out.objects.empty();
  return out;
}

}  // namespace kk::build
