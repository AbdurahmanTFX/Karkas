#include "kk/edit/builds.hpp"

#include <algorithm>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>
#include <system_error>
#include <tuple>
#include <utility>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

using Kinds = std::vector<BuildKind>;

#ifdef _WIN32
constexpr const char* kPython = "python";
constexpr bool kWindows = true;
#else
constexpr const char* kPython = "python3";
constexpr bool kWindows = false;
#endif

BuildKind gradle() {
  return {"gradle", "Gradle", "gradle assemble", "gradle run", "gradle test",
          {{"build.gradle", ""}, {"build.gradle.kts", ""}, {"settings.gradle", ""}, {"settings.gradle.kts", ""}}};
}

BuildKind maven() { return {"maven", "Maven", "mvn -q compile", "mvn -q exec:java", "mvn -q test", {{"pom.xml", ""}}}; }

Kinds of_node() {
  return {{"node", "Node.js", "", "", "node --test", {}},
          {"pnpm", "pnpm", "pnpm run build", "pnpm start", "pnpm test", {{"pnpm-lock.yaml", ""}}, "package.json"},
          {"yarn", "Yarn", "yarn run build", "yarn start", "yarn test", {{"yarn.lock", ""}}, "package.json"},
          {"bun", "Bun", "bun run build", "bun run start", "bun test", {{"bun.lock", ""}, {"bun.lockb", ""}}, "package.json"},
          {"deno", "Deno", "", "deno task start", "deno test", {{"deno.json", ""}, {"deno.jsonc", ""}}},
          {"npm", "npm", "npm run build", "npm start", "npm test", {{"package.json", ""}, {"package-lock.json", ""}}}};
}

// By language; what every language may have comes behind (everywhere()).
const std::map<std::string, Kinds, std::less<>>& table() {
  static const std::map<std::string, Kinds, std::less<>> kTable = [] {
    const std::string py = kPython;
    std::map<std::string, Kinds, std::less<>> t;
    t["cpp"] = {{"cmake", "CMake", "", "", "", {{"CMakeLists.txt", ""}}},
                {"meson", "Meson", "meson setup build && meson compile -C build", "", "meson test -C build", {{"meson.build", ""}}},
                {"xmake", "xmake", "xmake", "xmake run", "xmake test", {{"xmake.lua", ""}}},
                {"bazel", "Bazel", "bazel build //...", "", "bazel test //...", {{"MODULE.bazel", ""}, {"WORKSPACE", ""}, {"WORKSPACE.bazel", ""}}},
                {"scons", "SCons", "scons", "", "", {{"SConstruct", ""}}},
                {"ninja", "Ninja", "ninja", "", "", {{"build.ninja", ""}}},
                {"autotools", "Autotools", kWindows ? "sh ./configure && make" : "./configure && make", "", "make check", {{"configure", ""}}}};
    t["objc"] = {{"cmake", "CMake", "cmake -S . -B build && cmake --build build", "", "ctest --test-dir build", {{"CMakeLists.txt", ""}}},
                 {"meson", "Meson", "meson setup build && meson compile -C build", "", "meson test -C build", {{"meson.build", ""}}}};
    t["python"] = {{"pytest", "pytest", "", "", "pytest", {}},
                   {"uv", "uv", "uv sync", "", "uv run pytest", {{"uv.lock", ""}}, "pyproject.toml"},
                   {"poetry", "Poetry", "poetry install", "", "poetry run pytest", {{"poetry.lock", ""}}, "pyproject.toml"},
                   {"tox", "tox", "", "", "tox", {{"tox.ini", ""}}},
                   {"unittest", "unittest", "", "", py + " -m unittest", {}}};
    t["javascript"] = t["html"] = t["css"] = of_node();
    t["typescript"] = of_node();
    t["typescript"].insert(t["typescript"].begin() + 1, {"tsc", "TypeScript (tsc)", "npx tsc -p .", "", "node --test", {}});
    t["rust"] = {{"cargo", "Cargo", "cargo build", "cargo run", "cargo test", {{"Cargo.toml", ""}}}};
    t["go"] = {{"go", "Go", "go build ./...", "go run .", "go test ./...", {{"go.mod", ""}}}};
    t["java"] = {gradle(), maven()};
    t["kotlin"] = {gradle(), maven()};
    t["scala"] = {{"sbt", "sbt", "sbt compile", "sbt run", "sbt test", {{"build.sbt", ""}}},
                  {"scala-cli", "Scala CLI", "scala-cli compile .", "scala-cli run .", "scala-cli test .", {{"project.scala", ""}}},
                  gradle(),
                  maven()};
    t["csharp"] = t["fsharp"] = {{"dotnet", ".NET", "dotnet build", "dotnet run", "dotnet test", {{"*.sln", ""}, {"*.slnx", ""}, {"*.csproj", ""}, {"*.fsproj", ""}}}};
    t["swift"] = {{"swift", "SwiftPM", "swift build", "swift run", "swift test", {{"Package.swift", ""}}}};
    t["dart"] = {{"dart", "Dart", "dart pub get", "dart run", "dart test", {{"pubspec.yaml", ""}}},
                 {"flutter", "Flutter", "flutter pub get", "flutter run", "flutter test", {{"pubspec.yaml", "sdk: flutter"}}}};
    t["php"] = {{"php", "PHP", "", "php index.php", "phpunit", {}}, {"composer", "Composer", "composer install", "", "vendor/bin/phpunit", {{"composer.json", ""}}}};
    t["ruby"] = {{"ruby", "Ruby", "", "ruby main.rb", "rake test", {}},
                 {"rspec", "Bundler + RSpec", "bundle install", "", "bundle exec rspec", {{".rspec", ""}}},
                 {"bundler", "Bundler", "bundle install", "", "bundle exec rake test", {{"Gemfile", ""}}}};
    t["lua"] = {{"busted", "busted", "", "lua main.lua", "busted", {{".busted", ""}}}, {"luarocks", "LuaRocks", "luarocks make", "", "luarocks test", {{"*.rockspec", ""}}}};
    t["bash"] = {{"bats", "Bats", "", "", "bats tests", {}}};
    t["perl"] = {{"prove", "prove", "", "perl main.pl", "prove -lr t", {}}, {"makemaker", "MakeMaker", "perl Makefile.PL && make", "", "make test", {{"Makefile.PL", ""}}}};
    t["r"] = {{"testthat", "testthat", "", "Rscript main.R", "Rscript -e \"testthat::test_dir('tests')\"", {}},
              {"rpackage", "R package", "R CMD build .", "", "R CMD check .", {{"DESCRIPTION", ""}}}};
    t["julia"] = {{"julia", "Julia Pkg", "julia --project=. -e \"using Pkg; Pkg.instantiate()\"", "julia --project=. main.jl", "julia --project=. -e \"using Pkg; Pkg.test()\"",
                   {{"Project.toml", ""}}}};
    t["elixir"] = {{"mix", "Mix", "mix compile", "mix run", "mix test", {{"mix.exs", ""}}}};
    t["erlang"] = {{"rebar3", "Rebar3", "rebar3 compile", "", "rebar3 eunit", {{"rebar.config", ""}}}};
    t["haskell"] = {{"cabal", "Cabal", "cabal build all", "cabal run", "cabal test all", {{"cabal.project", ""}, {"*.cabal", ""}}},
                    {"stack", "Stack", "stack build", "stack run", "stack test", {{"stack.yaml", ""}}}};
    t["ocaml"] = {{"dune", "Dune", "dune build", "", "dune test", {{"dune-project", ""}}}};
    t["clojure"] = {{"clj", "Clojure CLI", "", "clojure -M -m main", "clojure -X:test", {{"deps.edn", ""}}},
                    {"lein", "Leiningen", "lein compile", "lein run", "lein test", {{"project.clj", ""}}}};
    t["zig"] = {{"zig", "Zig", "zig build", "zig build run", "zig build test", {{"build.zig", ""}}}};
    t["nim"] = {{"nimble", "Nimble", "nimble build", "nimble run", "nimble test", {{"*.nimble", ""}}}};
    return t;
  }();
  return kTable;
}

const Kinds& everywhere() {
  static const Kinds kKinds = {{"make", "Make", "make", "make run", "make test", {{"Makefile", ""}, {"makefile", ""}, {"GNUmakefile", ""}}},
                               {"just", "just", "just build", "just run", "just test", {{"justfile", ""}, {"Justfile", ""}, {".justfile", ""}}}};
  return kKinds;
}

// Each as it stands, with the space before it: a recipe of a Makefile, a list over several lines.
std::vector<std::string> lines_of(const std::string& text) {
  std::vector<std::string> out;
  std::istringstream in(text);
  for (std::string line; std::getline(in, line);) out.push_back(line);
  return out;
}

// A rule of a Makefile or a recipe of a justfile: "test:", "test: all", "test *args:", not "test := x".
bool has_target(const std::string& text, const std::string& name) {
  for (const auto& line : lines_of(text)) {
    if (!line.starts_with(name) && !line.starts_with("@" + name)) continue;
    const auto colon = line.find(':', name.size());
    if (colon == std::string::npos || line.substr(colon).starts_with(":=")) continue;
    const auto words = base::split(std::string(base::trim(std::string_view(line).substr(0, colon))), ' ');
    if (std::ranges::any_of(words, [&](const std::string& w) { return w == name || w == "@" + name; })) return true;
  }
  return false;
}

// What bare `make` makes: the first rule, or the one that is named as the goal. "" = no rule at all.
std::string first_target(const std::string& text) {
  for (const auto& line : lines_of(text)) {
    if (line.starts_with(".DEFAULT_GOAL")) return std::string(base::trim(line.substr(line.find('=') + 1)));
    if (line.empty() || std::string_view("\t #.").find(line.front()) != std::string_view::npos) continue;
    const auto colon = line.find(':');
    if (colon == std::string::npos || line.find('=') != std::string::npos) continue;  // a variable, one of the whole file or of a target
    const auto names = base::split_ws(line.substr(0, colon));
    if (names.empty() || names.front().find('%') != std::string::npos) continue;  // a pattern is never the goal
    return names.front();
  }
  return {};
}

// How this Makefile builds: bare `make` may start the program, take its files away or send it out. "" = it has nothing that builds.
std::string make_builds(const std::string& text) {
  const auto first = first_target(text);
  if (first == "all" || first == "build") return "make";
  for (const char* name : {"build", "all"}) {
    if (has_target(text, name)) return std::string("make ") + name;
  }
  static const std::set<std::string> kOther = {"", "run", "start", "serve", "dev", "watch", "clean", "distclean", "test", "tests", "check", "lint", "format", "fmt", "doc", "docs", "html", "help",
                                               "install", "uninstall", "setup", "deps", "deploy", "publish", "release", "push", "upload"};
  return kOther.contains(first) ? std::string() : std::string("make");
}

// A Makefile of a C++ project may be for its texts only.
bool compiles(const std::string& text) {
  for (const char* sign : {"$(CC)", "$(CXX)", "${CC}", "${CXX}", "gcc", "g++", "clang", "c++", ".cpp", ".cc", ".cxx", ".c", ".o", "cmake", "meson"}) {
    if (base::contains(text, sign)) return true;
  }
  return false;
}

std::string first_file(const fs::path& root, const std::vector<BuildMark>& marks) {
  std::error_code ec;
  for (const auto& m : marks) {
    std::vector<fs::path> files;
    if (m.file.starts_with("*")) {
      for (const auto& e : fs::directory_iterator(root, ec)) {
        if (e.is_regular_file(ec) && e.path().filename().string().ends_with(m.file.substr(1))) files.push_back(e.path());
      }
    } else if (fs::is_regular_file(root / m.file, ec)) {
      files.push_back(root / m.file);
    }
    for (const auto& f : files) {
      if (m.says.empty() || base::contains(base::read_file(f).value_or(""), m.says)) return f.string();
    }
  }
  return {};
}

// The wrapper that lies in the project brings the program in the version the project wants.
void take_wrapper(BuildKind& k, const fs::path& root, const std::string& program, const std::string& wrapper) {
  std::error_code ec;
  if (!fs::exists(root / (kWindows ? wrapper + (wrapper == "gradlew" ? ".bat" : ".cmd") : wrapper), ec)) return;
  for (auto* c : {&k.build, &k.run, &k.test}) {
    if (c->starts_with(program + " ")) *c = (kWindows ? ".\\" : "./") + wrapper + c->substr(program.size());
  }
}

void fit(BuildKind& k, const fs::path& root) {
  if (k.id == "gradle") take_wrapper(k, root, "gradle", "gradlew");
  if (k.id == "maven") take_wrapper(k, root, "mvn", "mvnw");
  if (k.id == "make" || k.id == "just") {
    const auto file = first_file(root, k.marks);
    if (file.empty()) return;
    const auto text = base::read_file(file).value_or("");
    if (k.id == "make") k.build = make_builds(text);
    if (!has_target(text, "run")) k.run.clear();
    if (!has_target(text, "test")) k.test = has_target(text, "check") ? k.id + " check" : "";
    if (k.id == "just" && !has_target(text, "build")) k.build.clear();
  }
  if (k.id == "npm" || k.id == "pnpm" || k.id == "yarn" || k.id == "bun") {
    const auto text = base::read_file(root / "package.json");
    if (!text) return;
    const auto package = nlohmann::json::parse(*text, nullptr, false);
    const auto has = [&](const char* script) {
      if (!package.is_object() || !package.contains("scripts") || !package["scripts"].is_object() || !package["scripts"].contains(script)) return false;
      const auto& said = package["scripts"][script];
      return !said.is_string() || !base::contains(said.get<std::string>(), "no test specified");  // `npm init` writes a test that only fails
    };
    if (!has("build")) k.build.clear();
    if (!has("start")) k.run.clear();
    if (!has("test") && k.id != "bun") k.test = "node --test";
  }
}

std::string id_of(std::string_view lang) {
  const auto word = base::to_lower(base::trim(lang));
  if (word == "html" || word == "css") return word;  // words of the card that make a page of a project, no languages of their own
  const auto* l = project::language_by_id(word);
  return l != nullptr ? l->id : std::string();
}

// What is started is the person's own matter with every build: "python3 main.py", "./app --level 3".
bool same_commands(const BuildKind& k, const project::Config& cfg) { return k.build == cfg.build_command && k.test == cfg.test_command; }
bool no_commands(const project::Config& cfg) { return cfg.build_command.empty() && cfg.test_command.empty(); }

// A command that Karkas wrote for this kind, now or before its file was as it is; one that is taken out is no other build.
bool from_kind(const BuildKind& k, const BuildKind& bare, const project::Config& cfg) {
  const auto one_of = [](const std::string& now, const std::string& fitted, const std::string& plain) { return now.empty() || now == fitted || now == plain; };
  return !no_commands(cfg) && one_of(cfg.build_command, k.build, bare.build) && one_of(cfg.test_command, k.test, bare.test);
}

std::string first_language(const project::Project& p) {
  const auto words = base::split(std::string(base::trim(p.lang.value)), ' ');
  return words.empty() || words.front().empty() ? std::string("cpp") : id_of(words.front());  // a card without `lang` is one of C++
}

// The language of C++ beside a main one of its own: a build of that one does not stand in the place of the build of the C++.
bool beside_cpp(const project::Project& p) { return project::project_has_cpp(p) && first_language(p) != "cpp"; }

std::vector<BuildKind> kinds_of(const project::Project& p, const fs::path& root) {
  auto out = build_kinds(first_language(p), root);
  if (!beside_cpp(p)) return out;
  const auto both = build_kinds("cpp");
  for (auto& k : out) {
    if (std::ranges::find(both, k.id, &BuildKind::id) == both.end()) k.build.clear();
  }
  return out;
}

constexpr std::string_view kOfCpp = "# of C++: ";  // lines of the card the person wrote for C++, while the project has none

std::string comment_of(std::string_view line) {
  for (std::size_t i = 1; i < line.size(); ++i) {
    if (line[i] == '#' && (line[i - 1] == ' ' || line[i - 1] == '\t')) return std::string(base::trim(line.substr(i)));
  }
  return {};
}

// The lines of `text` after a change; its last one ends as it did.
std::string joined(const std::vector<std::string>& lines, const std::string& text) {
  auto out = base::join(lines, "\n");
  if (text.ends_with('\n') && !out.ends_with('\n')) out += '\n';
  return out;
}

// project.ksl with `value` behind `key`: in the place of the line that is there, else behind `lang`; "" takes the line out. The comment on
// the line stays, and the ends of the lines are as they were.
std::string with_line(const std::string& text, const std::string& key, const std::string& value) {
  const std::string end = base::contains(text, "\r\n") ? "\r" : "";
  std::vector<std::string> out;
  bool there = false;
  for (const auto& line : lines_of(text)) {
    const auto t = base::trim(line);
    if (t.substr(0, t.find_first_of(" \t")) != key) {
      out.push_back(line);
      continue;
    }
    const auto comment = comment_of(t);
    if (!value.empty() && !std::exchange(there, true)) out.push_back(project::format_line(key, value) + (comment.empty() ? "" : "  " + comment) + end);
    else if (!comment.empty()) out.push_back(comment + end);
  }
  if (!there && !value.empty()) {
    auto at = std::ranges::find_if(out, [](const std::string& l) { return base::trim(l).starts_with("lang"); });
    if (at == out.end()) at = std::ranges::find_if(out, [](const std::string& l) { return base::trim(l).starts_with("@project"); });
    if (at != out.end()) ++at;
    out.insert(at, project::format_line(key, value) + end);
  }
  return joined(out, text);
}

// The card without the line of C++ behind `key`: one the person wrote stays as a comment, one that Karkas writes by itself goes.
std::string without_cpp(const std::string& text, const std::string& key, const std::string& usual) {
  auto lines = lines_of(text);
  std::erase_if(lines, [&](const std::string& l) { return base::split_ws(l) == std::vector<std::string>{key, usual}; });
  for (auto& l : lines) {
    const auto t = base::trim(l);
    if (t.substr(0, t.find_first_of(" \t")) == key) l = std::string(kOfCpp) + l;
  }
  return joined(lines, text);
}

// The other way: the lines the person had, else the usual ones.
std::string with_cpp(const std::string& text, const std::string& key, const std::string& usual, bool set) {
  auto lines = lines_of(text);
  for (auto& l : lines) {
    const auto t = base::trim(l);
    if (set || !t.starts_with(kOfCpp) || !t.substr(kOfCpp.size()).starts_with(key + " ")) continue;
    l = l.substr(l.find(kOfCpp) + kOfCpp.size());
    set = true;
  }
  const auto out = joined(lines, text);
  return set ? out : with_line(out, key, usual);
}

// Writes the card; one that cannot be read afterwards is put back.
VoidResult write_card(const fs::path& root, const std::string& before, const std::string& after) {
  if (before == after) return {};
  const auto file = root / "project.ksl";
  if (auto w = base::write_file(file, after); !w) return w;
  if (auto read = project::load_schema(root); !read) {
    (void)base::write_file(file, before);
    return std::unexpected(read.error());
  }
  return {};
}

// In place of those of `was`. A command to start the program that is not from there is the person's and stays.
VoidResult write_commands(const fs::path& root, const project::Config& cfg, const BuildKind& was, const BuildKind& k) {
  const auto set = [&](std::string_view section, std::string_view key, const std::string& now, const std::string& then) -> VoidResult {
    if (now == then) return {};
    return project::write_config_value(root, section, key, then.empty() ? std::nullopt : std::optional<std::string>(then));
  };
  if (auto w = set("project", "build_command", cfg.build_command, k.build); !w) return w;
  if (cfg.run_command.empty() || cfg.run_command == was.run) {
    if (auto w = set("project", "run_command", cfg.run_command, k.run); !w) return w;
  }
  return set("test", "command", cfg.test_command, k.test);
}

constexpr std::string_view kOwnWas = "# own: ";  // commands of the person's own in karkas.toml, while a kind of build stands in their place

struct Setting {
  std::string_view section, key;
  std::string value;
};
std::vector<Setting> own_settings(const project::Config& cfg) { return {{"project", "build_command", cfg.build_command}, {"test", "command", cfg.test_command}}; }

// Where `key` of `section` stands in the lines of karkas.toml, and how many lines it takes; {0, 0} = nowhere. `mark`: what stands before it.
std::pair<std::size_t, std::size_t> setting_at(const std::vector<std::string>& lines, const Setting& s, std::string_view mark) {
  std::string in;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    auto t = base::trim(lines[i]);
    if (t.starts_with("[")) in = std::string(base::trim(t.substr(1, t.find(']') - 1)));
    if (in != s.section || !t.starts_with(mark)) continue;
    t.remove_prefix(mark.size());
    const auto eq = t.find('=');
    if (eq == std::string_view::npos || base::trim(t.substr(0, eq)) != s.key) continue;
    const auto value = base::trim(t.substr(eq + 1));
    for (const char* quotes : {"\"\"\"", "\'\'\'"}) {
      if (!value.starts_with(quotes) || value.find(quotes, 3) != std::string_view::npos) continue;
      for (std::size_t n = i + 1; n < lines.size(); ++n) {
        if (base::contains(lines[n], quotes)) return {i, n - i + 1};
      }
    }
    return {i, 1};
  }
  return {0, 0};
}

// karkas.toml with the commands of the person's own as comments, where they stood. They would be gone for good.
std::string own_kept(const std::string& text, const project::Config& cfg) {
  auto lines = lines_of(text);
  for (const auto& s : own_settings(cfg)) {
    if (const auto [at, n] = setting_at(lines, s, kOwnWas); n > 0) lines.erase(lines.begin() + static_cast<long>(at));
    const auto [at, n] = setting_at(lines, s, {});
    if (n == 0) continue;  // none, or one of the settings of the computer
    const auto line = n == 1 ? std::string(base::trim(lines[at])) : std::string(s.key) + " = " + base::quote(s.value);
    lines.erase(lines.begin() + static_cast<long>(at), lines.begin() + static_cast<long>(at + n));
    lines.insert(lines.begin() + static_cast<long>(at), std::string(kOwnWas) + line);
  }
  return joined(lines, text);
}

// And back, in the place of the commands that are there now.
std::string own_back(const std::string& text, const project::Config& cfg) {
  auto lines = lines_of(text);
  for (const auto& s : own_settings(cfg)) {
    if (setting_at(lines, s, kOwnWas).second == 0) continue;
    if (const auto [at, n] = setting_at(lines, s, {}); n > 0) lines.erase(lines.begin() + static_cast<long>(at), lines.begin() + static_cast<long>(at + n));
    const auto at = setting_at(lines, s, kOwnWas).first;
    lines[at] = std::string(base::trim(lines[at]).substr(kOwnWas.size()));
  }
  return joined(lines, text);
}

// Writes karkas.toml anew; one that cannot be read afterwards is put back.
VoidResult rewrite_settings(const fs::path& root, std::string (*change)(const std::string&, const project::Config&), const project::Config& cfg) {
  const auto file = root / "karkas.toml";
  const auto before = base::read_file(file);
  if (!before) return {};  // no settings of its own
  const auto after = change(*before, cfg);
  if (after == *before) return {};
  if (auto w = base::write_file(file, after); !w) return w;
  if (auto read = project::load_config(root); !read) {
    (void)base::write_file(file, *before);
    return std::unexpected(read.error());
  }
  return {};
}

// The card and the settings as they are, and the kind of build they have.
struct Now {
  std::string card;
  project::Project project;
  project::Config cfg;
  BuildKind kind;
};

Result<Now> read_now(const fs::path& root) {
  auto text = base::read_file(root / "project.ksl");
  if (!text) return std::unexpected(text.error());
  auto p = project::parse_project_text(*text, "project.ksl");
  if (!p) return std::unexpected(p.error());
  auto cfg = project::load_config(root);
  if (!cfg) return std::unexpected(cfg.error());
  Now out{std::move(*text), std::move(*p), std::move(*cfg), {}};
  const auto id = present_build(out.project, out.cfg, root);
  out.kind.id = id;
  for (auto& k : kinds_of(out.project, root)) {
    if (k.id == id) out.kind = std::move(k);
  }
  for (const auto& bare : build_kinds(first_language(out.project))) {  // chosen before its file was there
    if (bare.id == id && out.cfg.run_command == bare.run) out.kind.run = bare.run;
  }
  return out;
}

}  // namespace

std::vector<BuildKind> build_kinds(std::string_view lang) {
  const auto it = table().find(id_of(lang));
  if (it == table().end()) return {};
  auto out = it->second;
  out.insert(out.end(), everywhere().begin(), everywhere().end());
  return out;
}

std::vector<BuildKind> build_kinds(std::string_view lang, const fs::path& root) {
  auto out = build_kinds(lang);
  for (auto& k : out) {
    fit(k, root);
    // A language that is tested without any file of a build is tested so beside a Makefile without tests, too.
    if ((k.id == "make" || k.id == "just") && k.test.empty() && out.front().marks.empty()) k.test = out.front().test;
  }
  return out;
}

std::optional<BuildKind> found_build(const fs::path& root, std::string_view lang) {
  const auto kinds = build_kinds(lang, root);
  // Make and just do all sorts of work in a project of any language: they are its build where the language cannot go without one.
  const auto guessed = [&](const BuildKind& k) {
    if (k.id != "make" && k.id != "just") return true;
    if (kinds.front().marks.empty() || (k.build.empty() && k.test.empty())) return false;
    return id_of(lang) != "cpp" || compiles(base::read_file(first_file(root, k.marks)).value_or(""));
  };
  // What a file says is more than that it is there: a pubspec.yaml is one of Dart, with "sdk: flutter" one of Flutter.
  for (const bool says : {true, false}) {
    for (const auto& k : kinds) {
      if (std::ranges::any_of(k.marks, [](const BuildMark& m) { return !m.says.empty(); }) == says && !first_file(root, k.marks).empty() && guessed(k)) return k;
    }
  }
  return std::nullopt;
}

std::string missing_file(const BuildKind& kind, const fs::path& root) {
  auto marks = kind.marks;
  for (auto& m : marks) m.says.clear();
  const auto file = !kind.file.empty() ? kind.file : marks.empty() ? std::string() : marks.front().file;
  if (file.empty() || !first_file(root, kind.file.empty() ? marks : std::vector<BuildMark>{{kind.file, ""}}).empty()) return {};
  return file;
}

std::string present_build(const project::Project& p, const project::Config& cfg, const fs::path& root) {
  const auto kinds = kinds_of(p, root), bare = build_kinds(first_language(p));
  const auto& said = p.build.value;
  if (said == kOwnKind) return std::string(kOwnKind);
  // Two kinds may have the same commands: the card says which one it is.
  for (std::size_t i = 0; i < kinds.size(); ++i) {
    if (kinds[i].id == said && (same_commands(kinds[i], cfg) || from_kind(kinds[i], bare[i], cfg))) return said;
  }
  // Karkas builds C++ by itself as long as the card names no other build.
  if (no_commands(cfg)) return project::project_has_cpp(p) && (said.empty() || said.starts_with("cmake")) ? std::string(kCmakeKind) : std::string();
  for (const auto& k : kinds) {
    if (same_commands(k, cfg)) return k.id;
  }
  return std::string(kOwnKind);
}

VoidResult choose_build(const fs::path& root, std::string_view lang, std::string_view kind) {
  const auto now = read_now(root);
  if (!now) return std::unexpected(now.error());
  const auto kinds = id_of(lang) == first_language(now->project) ? kinds_of(now->project, root) : build_kinds(lang, root);
  const auto it = std::ranges::find(kinds, kind, &BuildKind::id);
  if (kind != kOwnKind && it == kinds.end()) return fail("build", "no build \"" + std::string(kind) + "\" is known for " + std::string(lang));
  // The word of every project before ADR 0129 stays the one for CMake.
  const std::string word = kind == kCmakeKind && id_of(lang) == "cpp" ? std::string("cmake-ninja") : std::string(kind);
  if (auto w = write_card(root, now->card, with_line(now->card, "build", word)); !w) return w;
  if (kind == kOwnKind) return now->kind.id == kOwnKind && !no_commands(now->cfg) ? VoidResult{} : rewrite_settings(root, own_back, now->cfg);
  auto cfg = now->cfg;
  if (now->kind.id == kOwnKind) {
    if (auto w = rewrite_settings(root, own_kept, cfg); !w) return w;
    auto rest = project::load_config(root);
    if (!rest) return std::unexpected(rest.error());
    cfg = std::move(*rest);
  }
  return write_commands(root, cfg, now->kind, *it);
}

Result<bool> fit_build(const fs::path& root) {
  const auto now = read_now(root);
  if (!now) return std::unexpected(now.error());
  const auto& said = now->project.build.value;
  const auto kinds = kinds_of(now->project, root), bare = build_kinds(first_language(now->project));
  const auto it = std::ranges::find(kinds, said, &BuildKind::id);
  if (said.empty() || it == kinds.end() || now->kind.id != said) return false;
  const auto& was = bare[static_cast<std::size_t>(it - kinds.begin())];
  bool changed = false;
  for (const auto& [section, key, had, plain, fits] :
       {std::tuple("project", "build_command", now->cfg.build_command, was.build, it->build), std::tuple("project", "run_command", now->cfg.run_command, was.run, it->run),
        std::tuple("test", "command", now->cfg.test_command, was.test, it->test)}) {
    if (had.empty() || had != plain || had == fits) continue;
    if (auto w = project::write_config_value(root, section, key, fits.empty() ? std::nullopt : std::optional(fits)); !w) return std::unexpected(w.error());
    changed = true;
  }
  return changed;
}

VoidResult choose_languages(const fs::path& root, const std::vector<std::string>& langs) {
  const auto now = read_now(root);
  if (!now) return std::unexpected(now.error());
  std::vector<std::string> words;
  for (const auto& l : langs) {
    const auto id = id_of(l);
    if (id.empty() && base::to_lower(l) != "auto") return fail("lang", "no language \"" + l + "\" is known");
    const auto word = id.empty() ? std::string("auto") : id;
    if (std::ranges::find(words, word) == words.end()) words.push_back(word);
  }
  if (words.empty()) return fail("lang", "name a language");
  if (words.size() > 1 && std::ranges::find(words, "auto") != words.end()) return fail("lang", "auto stands alone: the code says the languages then");
  const bool cpp = std::ranges::find(words, "cpp") != words.end();
  const bool own = now->kind.id == kOwnKind;
  auto card = with_line(now->card, "lang", base::join(words, " "));
  if (cpp) {
    card = with_cpp(with_cpp(card, "test", "doctest", now->project.test.set), "std", "c++20", now->project.std.set);
  } else {
    card = without_cpp(without_cpp(card, "std", "c++20"), "test", "doctest");
  }
  const bool other_main = words.front() != first_language(now->project);
  if (own && other_main && now->project.build.set) card = with_line(card, "build", std::string(kOwnKind));  // of none of the kinds of the new one
  if (auto w = write_card(root, now->card, card); !w) return w;
  if (auto w = project::write_config_value(root, "project", "lang", base::join(words, " ")); !w) return w;
  // The main language has its build, whatever stands beside it. The commands of another one before it go, whatever comes.
  if (own || (!now->kind.id.empty() && !other_main && now->project.lang.set)) return {};
  if (auto w = write_commands(root, now->cfg, now->kind, {}); !w) return w;
  if (words.front() == "auto") return write_card(root, card, with_line(card, "build", ""));
  const auto found = found_build(root, words.front());
  return choose_build(root, words.front(), found ? found->id : build_kinds(words.front()).front().id);
}

}  // namespace kk::edit
