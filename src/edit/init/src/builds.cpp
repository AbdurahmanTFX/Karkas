#include "kk/edit/builds.hpp"

#include <algorithm>
#include <map>
#include <nlohmann/json.hpp>
#include <system_error>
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

// A rule of a Makefile or a recipe of a justfile: "test:", "test: all", "test *args:", not "test := x".
bool has_target(const std::string& text, const std::string& name) {
  for (const auto& line : base::split(text, '\n')) {
    if (!line.starts_with(name) && !line.starts_with("@" + name)) continue;
    const auto colon = line.find(':', name.size());
    if (colon == std::string::npos || line.substr(colon).starts_with(":=")) continue;
    const auto words = base::split(std::string(base::trim(std::string_view(line).substr(0, colon))), ' ');
    if (std::ranges::any_of(words, [&](const std::string& w) { return w == name || w == "@" + name; })) return true;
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
    if (!has_target(text, "run")) k.run.clear();
    if (!has_target(text, "test")) k.test = has_target(text, "check") ? k.id + " check" : "";
    if (k.id == "just" && !has_target(text, "build")) k.build.clear();
  }
  if (k.id == "npm" || k.id == "pnpm" || k.id == "yarn" || k.id == "bun") {
    const auto text = base::read_file(root / "package.json");
    if (!text) return;
    const auto package = nlohmann::json::parse(*text, nullptr, false);
    const auto has = [&](const char* script) { return package.is_object() && package.contains("scripts") && package["scripts"].is_object() && package["scripts"].contains(script); };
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

std::string first_language(const project::Project& p) {
  const auto words = base::split(std::string(base::trim(p.lang.value)), ' ');
  return words.empty() || words.front().empty() ? std::string("cpp") : id_of(words.front());  // a card without `lang` is one of C++
}

// project.ksl with `value` behind `key`: in the place of the line that is there, else behind `lang`; "" takes the line out.
std::string with_line(const std::string& text, const std::string& key, const std::string& value) {
  std::vector<std::string> out;
  bool there = false;
  for (const auto& line : base::split(text, '\n')) {
    const auto t = base::trim(line);
    if (t.substr(0, t.find_first_of(" \t")) != key) {
      out.push_back(line);
      continue;
    }
    if (!value.empty() && !std::exchange(there, true)) out.push_back(project::format_line(key, value));
  }
  if (!there && !value.empty()) {
    auto at = std::ranges::find_if(out, [](const std::string& l) { return base::trim(l).starts_with("lang"); });
    if (at == out.end()) at = std::ranges::find_if(out, [](const std::string& l) { return base::trim(l).starts_with("@project"); });
    if (at != out.end()) ++at;
    out.insert(at, project::format_line(key, value));
  }
  auto joined = base::join(out, "\n");
  if (text.ends_with('\n') && !joined.ends_with('\n')) joined += '\n';
  return joined;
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
  for (auto& k : build_kinds(first_language(out.project), root)) {
    if (k.id == id) out.kind = std::move(k);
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
  for (auto& k : out) fit(k, root);
  return out;
}

std::optional<BuildKind> found_build(const fs::path& root, std::string_view lang) {
  const auto kinds = build_kinds(lang, root);
  // What a file says is more than that it is there: a pubspec.yaml is one of Dart, with "sdk: flutter" one of Flutter.
  for (const bool says : {true, false}) {
    for (const auto& k : kinds) {
      if (std::ranges::any_of(k.marks, [](const BuildMark& m) { return !m.says.empty(); }) == says && !first_file(root, k.marks).empty()) return k;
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
  const auto lang = first_language(p);
  const auto kinds = build_kinds(lang, root);
  const auto& said = p.build.value;
  if (said == kOwnKind) return std::string(kOwnKind);
  // Two kinds may have the same commands: the card says which one it is.
  for (const auto& k : kinds) {
    if (k.id == said && same_commands(k, cfg)) return k.id;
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
  const auto kinds = build_kinds(lang, root);
  const auto it = std::ranges::find(kinds, kind, &BuildKind::id);
  if (kind != kOwnKind && it == kinds.end()) return fail("build", "no build \"" + std::string(kind) + "\" is known for " + std::string(lang));
  // The word of every project before ADR 0129 stays the one for CMake.
  const std::string word = kind == kCmakeKind && id_of(lang) == "cpp" ? std::string("cmake-ninja") : std::string(kind);
  if (auto w = write_card(root, now->card, with_line(now->card, "build", word)); !w) return w;
  return kind == kOwnKind ? VoidResult{} : write_commands(root, now->cfg, now->kind, *it);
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
    if (!now->project.std.set) card = with_line(card, "std", "c++20");
    if (!now->project.test.set) card = with_line(card, "test", "doctest");
  } else {
    card = with_line(with_line(card, "std", ""), "test", "");
  }
  if (auto w = write_card(root, now->card, card); !w) return w;
  if (auto w = project::write_config_value(root, "project", "lang", base::join(words, " ")); !w) return w;
  // The main language has its build, whatever stands beside it. The commands of another one before it go, whatever comes.
  if (own || (!now->kind.id.empty() && words.front() == first_language(now->project) && now->project.lang.set)) return {};
  if (auto w = write_card(root, card, with_line(card, "build", "")); !w) return w;
  if (auto w = write_commands(root, now->cfg, now->kind, {}); !w) return w;
  if (words.front() == "auto") return {};
  const auto found = found_build(root, words.front());
  return choose_build(root, words.front(), found ? found->id : build_kinds(words.front()).front().id);
}

}  // namespace kk::edit
