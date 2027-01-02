#include "kk/edit/builds.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <functional>
#include <iterator>
#include <map>
#include <nlohmann/json.hpp>
#include <system_error>
#include <utility>

#include "card_lines.hpp"
#include "command_lines.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/project/config.hpp"
#include "kk/project/lang.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "makefile.hpp"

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
    t["php"] = {{"php", "PHP", "", "php index.php", "phpunit", {}, "", {{"phpunit.xml", ""}, {"phpunit.xml.dist", ""}}}, {"composer", "Composer", "composer install", "", "vendor/bin/phpunit", {{"composer.json", ""}}}};
    t["ruby"] = {{"ruby", "Ruby", "", "ruby main.rb", "rake test", {}, "", {{"Rakefile", ""}}},
                 {"rspec", "Bundler + RSpec", "bundle install", "", "bundle exec rspec", {{".rspec", ""}}},
                 {"bundler", "Bundler", "bundle install", "", "bundle exec rake test", {{"Gemfile", ""}}}};
    t["lua"] = {{"busted", "busted", "", "lua main.lua", "busted", {{".busted", ""}}, "", {{"spec/*.lua", ""}}}, {"luarocks", "LuaRocks", "luarocks make", "", "luarocks test", {{"*.rockspec", ""}}}};
    t["bash"] = {{"bats", "Bats", "", "", "bats tests", {}, "", {{"tests/*.bats", ""}}}};
    t["perl"] = {{"prove", "prove", "", "perl main.pl", "prove -lr t", {}, "", {{"t/*.t", ""}}}, {"makemaker", "MakeMaker", "perl Makefile.PL && make", "", "make test", {{"Makefile.PL", ""}}}};
    t["r"] = {{"testthat", "testthat", "", "Rscript main.R", "Rscript -e \"testthat::test_dir('tests')\"", {}, "", {{"tests/test*.R", ""}}},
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

std::string first_file(const fs::path& root, const std::vector<BuildMark>& marks) {
  std::error_code ec;
  for (const auto& m : marks) {
    std::vector<fs::path> files;
    if (const auto star = m.file.find('*'); star != std::string::npos) {
      const auto begins = fs::path(m.file.substr(0, star)).filename().string(), ends = m.file.substr(star + 1);
      for (const auto& e : fs::directory_iterator(root / fs::path(m.file).parent_path(), ec)) {
        const auto name = e.path().filename().string();
        if (name.size() >= begins.size() + ends.size() && name.starts_with(begins) && name.ends_with(ends) && e.is_regular_file(ec)) files.push_back(e.path());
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
  // "lua main.lua": without that file the program is the one of the entry block, which is found by itself (docs/adr/0079).
  if (const auto words = base::split_ws(k.run); !words.empty()) {
    std::error_code ec;
    if (const fs::path file = words.back(); file.has_extension() && file.string().front() != '.' && !fs::exists(root / file, ec)) k.run.clear();
  }
  if (k.id == "gradle") take_wrapper(k, root, "gradle", "gradlew");
  if (k.id == "maven") take_wrapper(k, root, "mvn", "mvnw");
  if (k.id == "make" || k.id == "just") {
    const auto file = first_file(root, k.marks);
    if (file.empty()) return;
    const auto text = base::read_file(file).value_or("");
    if (k.id == "make") k.build = make_builds(text);
    if (!has_target(text, "run")) k.run.clear();
    k.test.clear();
    for (const char* name : {"check", "test"}) {
      if (stays_here(text, name)) k.test = k.id + " " + name;
    }
    if (k.id == "just" && !stays_here(text, "build")) k.build.clear();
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

// Writes karkas.toml; one that cannot be read afterwards is an error.
VoidResult write_settings(const fs::path& root, const std::string& before, const std::string& after) {
  if (before == after) return {};
  project::Config probe;
  if (auto read = project::apply_config_text(probe, after, "karkas.toml"); !read) return read;
  return base::write_file(root / "karkas.toml", after);
}

// All of a change or nothing: what was written before the step that failed is taken back.
VoidResult whole(const fs::path& root, const std::function<VoidResult()>& change) {
  const auto card = base::read_file(root / "project.ksl"), settings = base::read_file(root / "karkas.toml");
  auto done = change();
  if (done) return done;
  if (card) (void)base::write_file(root / "project.ksl", *card);
  std::error_code ec;
  if (settings) (void)base::write_file(root / "karkas.toml", *settings);
  else fs::remove(root / "karkas.toml", ec);
  return done;
}

std::array<std::string, 3> commands(const BuildKind& k) { return {k.build, k.run, k.test}; }
std::array<std::string, 3> commands(const project::Config& cfg) { return {cfg.build_command, cfg.run_command, cfg.test_command}; }

// The card and the settings as they are, and the kind of build they have.
struct Now {
  std::string card, settings;
  project::Project project;
  project::Config cfg;
  std::string kind;
  std::optional<std::pair<BuildKind, BuildKind>> of;  // the kind the commands may be from: as the files want it, and without them

  // A command Karkas wrote for that kind, now or before its file was as it is. Whatever else stands there is the person's.
  [[nodiscard]] std::array<bool, 3> own() const {
    std::array<bool, 3> out{};
    const auto there = commands(cfg);
    const auto fitted = of ? commands(of->first) : there, bare = of ? commands(of->second) : there;
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = !there[i].empty() && (!of || (there[i] != fitted[i] && there[i] != bare[i]));
    return out;
  }
};

Result<Now> read_now(const fs::path& root) {
  auto text = base::read_file(root / "project.ksl");
  if (!text) return std::unexpected(text.error());
  auto p = project::parse_project_text(*text, "project.ksl");
  if (!p) return std::unexpected(p.error());
  auto cfg = project::load_config(root);
  if (!cfg) return std::unexpected(cfg.error());
  Now out{std::move(*text), base::read_file(root / "karkas.toml").value_or(""), std::move(*p), std::move(*cfg), {}, {}};
  out.kind = present_build(out.project, out.cfg, root);
  // Of no kind, but by the word of the card one of them was the person's start.
  const auto& word = out.project.build.value;
  const std::string id = out.kind == kOwnKind || out.kind.empty() ? (word == "cmake-ninja" ? std::string(kCmakeKind) : word) : out.kind;
  const auto fitted = kinds_of(out.project, root), bare = build_kinds(first_language(out.project));
  for (std::size_t i = 0; i < fitted.size(); ++i) {
    if (fitted[i].id == id) out.of = std::pair(fitted[i], bare[i]);
  }
  return out;
}

// Whether the file of the kind is there and can be read; before, nobody knows what it has.
bool has_its_file(const BuildKind& k, const fs::path& root) {
  if (!missing_file(k, root).empty()) return false;
  const auto package = base::read_file(root / "package.json");
  return k.file != "package.json" && k.id != "npm" ? true : package && nlohmann::json::parse(*package, nullptr, false).is_object();
}

std::string program_of(const std::string& command) { return command.substr(0, command.find(' ')); }

// An edited command of the language it has: "pytest -q -x" starts what a build of Python starts. "./tools/test.sh" is of none.
bool of_language(const Now& now, const fs::path& root) {
  auto kinds = build_kinds(first_language(now.project), root);
  std::ranges::copy(build_kinds(first_language(now.project)), std::back_inserter(kinds));
  return std::ranges::any_of(kinds, [&](const BuildKind& k) {
    return std::ranges::any_of(commands(k), [&](const std::string& c) {
      return !c.empty() && ((!now.cfg.build_command.empty() && program_of(c) == program_of(now.cfg.build_command)) || (!now.cfg.test_command.empty() && program_of(c) == program_of(now.cfg.test_command)));
    });
  });
}

// What comes with a build of the language: "cargo run", not "python3 game.py".
bool starts_language(const Now& now) {
  const auto kinds = build_kinds(first_language(now.project));
  return std::ranges::any_of(kinds, [&](const BuildKind& k) { return k.run == now.cfg.run_command; });
}

// What the build starts is here, too: the packages of npm, pytest in the environment of uv.
bool has_packages(const BuildKind& k, const fs::path& root) {
  if (k.id == "uv" || k.id == "poetry") return base::contains(base::read_file(root / (k.id + ".lock")).value_or(""), "name = \"pytest\"");
  if (k.file != "package.json" && k.id != "npm") return true;
  const auto package = nlohmann::json::parse(base::read_file(root / "package.json").value_or(""), nullptr, false);
  if (!package.is_object()) return false;
  const auto wants = [&](const char* what) { return package.contains(what) && package[what].is_object() && !package[what].empty(); };
  std::error_code ec;
  return (!wants("dependencies") && !wants("devDependencies")) || fs::exists(root / "node_modules", ec) || fs::exists(root / ".pnp.cjs", ec);
}

// karkas.toml with the commands of `k` in the place of those of the kind before. Those of the person's own are kept as comments; what starts the
// program belongs to no build and stays when it is theirs. Without `k` the language goes, and what starts its programs with it.
Result<std::string> with_commands(const Now& now, const std::optional<BuildKind>& k, const std::string& waits_for) {
  auto text = with_awaits(now.settings, false);
  const Owner owner{first_language(now.project), now.kind == kCmakeKind};
  const auto there = commands(now.cfg), then = commands(k.value_or(BuildKind{}));
  const auto own = now.own();
  const bool start_goes = !k && starts_language(now);
  for (std::size_t i = 0; i < kCommands.size(); ++i) {
    const auto& c = kCommands[i];
    const bool starts = c.key == kRunCommand.key;
    if (own[i] && (!starts || start_goes || there[i] == then[i])) text = kept(text, c, there[i], owner);
    if (own[i] && starts && !start_goes) continue;
    if (there[i] != then[i]) {
      auto set = project::set_config_value(text, c.section, c.key, then[i].empty() ? std::nullopt : std::optional(then[i]));
      if (!set) return fail("build", fmt::format("karkas.toml: [{}] {} stands there in a way Karkas cannot change. Write it as a line of its own under [{}]: {}", c.section, c.key, c.section, set.error().message));
      text = std::move(*set);
    }
    if (!then[i].empty()) text = with_waits(text, c, waits_for);
  }
  return text;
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
    return id_of(lang) != "cpp" || (!k.build.empty() && compiles_cpp(base::read_file(first_file(root, k.marks)).value_or("")));
  };
  // What a file says is more than that it is there: a pubspec.yaml is one of Dart, with "sdk: flutter" one of Flutter.
  for (const bool says : {true, false}) {
    for (const auto& k : kinds) {
      if (std::ranges::any_of(k.marks, [](const BuildMark& m) { return !m.says.empty(); }) == says && !first_file(root, k.marks).empty() && guessed(k)) return k;
    }
  }
  for (const auto& k : kinds) {
    if (!first_file(root, k.tests).empty()) return k;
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
  // With tests of the person's own it is still CMake that builds.
  if (first_language(p) == "cpp" && cfg.build_command.empty() && (said.empty() || said.starts_with("cmake"))) return std::string(kCmakeKind);
  return std::string(kOwnKind);
}

std::optional<BuildKind> ready_build(const fs::path& root, std::string_view lang) {
  auto found = found_build(root, lang);
  if (!found || !has_packages(*found, root)) return std::nullopt;
  const auto words = base::split_ws(found->build.empty() ? found->test : found->build);
  // One of the project's own, like ./gradlew, is here; C++ is built by nobody else, and is told what is missing.
  if (words.empty() || words.front().starts_with(".") || id_of(lang) == "cpp" || !base::find_installed(words.front()).empty()) return found;
  return std::nullopt;
}

namespace {

VoidResult chosen(const fs::path& root, std::string_view lang, std::string_view kind) {
  const auto now = read_now(root);
  if (!now) return std::unexpected(now.error());
  const auto kinds = id_of(lang) == first_language(now->project) ? kinds_of(now->project, root) : build_kinds(lang, root);
  const auto it = std::ranges::find(kinds, kind, &BuildKind::id);
  if (kind != kOwnKind && it == kinds.end()) return fail("build", "no build \"" + std::string(kind) + "\" is known for " + std::string(lang));
  // The word of every project before ADR 0129 stays the one for CMake.
  std::string word = kind == kCmakeKind && id_of(lang) == "cpp" ? std::string("cmake-ninja") : std::string(kind), text;
  project::Config said;
  if (kind == kOwnKind) {
    const auto back = own_back(with_awaits(now->settings, false), first_language(now->project), now->own());
    text = back.text;
    if (auto read = project::apply_config_text(said, text, "karkas.toml"); !read) return read;
    if (back.by_cmake && said.build_command.empty()) word = "cmake-ninja";
  } else {
    auto with = with_commands(*now, *it, has_its_file(*it, root) ? std::string() : missing_file(*it, root).empty() ? "package.json that can be read" : missing_file(*it, root));
    if (!with) return std::unexpected(with.error());
    text = std::move(*with);
    if (auto read = project::apply_config_text(said, text, "karkas.toml"); !read) return read;
    if (said.build_command != it->build || said.test_command != it->test) {
      return fail("build", "karkas.toml names the commands in a way Karkas cannot change. Write them as lines of their own: build_command under [project], command under [test]");
    }
  }
  if (auto w = write_settings(root, now->settings, text); !w) return w;
  return write_card(root, now->card, with_line(now->card, "build", word));
}

}  // namespace

VoidResult choose_build(const fs::path& root, std::string_view lang, std::string_view kind) {
  return whole(root, [&] { return chosen(root, lang, kind); });
}

Result<bool> fit_build(const fs::path& root) {
  const auto settings = base::read_file(root / "karkas.toml").value_or("");
  const bool awaits = awaits_build(settings);
  if (!awaits && std::ranges::none_of(kCommands, [&](const Command& c) { return waits(settings, c); })) return false;
  const auto now = read_now(root);
  if (!now) return std::unexpected(now.error());
  const auto there = commands(now->cfg);
  if (awaits) {
    if (!no_commands(now->cfg) || now->project.build.set) return false;
    const auto found = ready_build(root, first_language(now->project));
    if (!found) return false;
    if (auto w = choose_build(root, first_language(now->project), found->id); !w) return std::unexpected(w.error());
    return true;
  }
  if (!now->of || !has_its_file(now->of->first, root)) return false;
  const auto fits = commands(now->of->first), bare = commands(now->of->second);
  bool changed = false;
  auto text = settings;
  for (std::size_t i = 0; i < kCommands.size(); ++i) {
    if (!waits(text, kCommands[i])) continue;
    text = with_waits(text, kCommands[i], "");
    if (there[i] != bare[i] || there[i] == fits[i]) continue;  // written over by the person, or right as it is
    auto set = project::set_config_value(text, kCommands[i].section, kCommands[i].key, fits[i].empty() ? std::nullopt : std::optional(fits[i]));
    if (!set) return std::unexpected(set.error());
    text = std::move(*set);
    changed = true;
  }
  if (auto w = write_settings(root, settings, text); !w) return std::unexpected(w.error());
  return changed;
}

VoidResult choose_languages(const fs::path& root, const std::vector<std::string>& langs) {
  std::vector<std::string> words;
  for (const auto& l : langs) {
    const auto id = id_of(l);
    if (id.empty() && base::to_lower(l) != "auto") return fail("lang", "no language \"" + l + "\" is known");
    const auto word = id.empty() ? std::string("auto") : id;
    if (std::ranges::find(words, word) == words.end()) words.push_back(word);
  }
  if (words.empty()) return fail("lang", "name a language");
  if (words.size() > 1 && std::ranges::find(words, "auto") != words.end()) return fail("lang", "auto stands alone: the code says the languages then");
  const auto now = read_now(root);
  if (!now) return std::unexpected(now.error());
  auto card = with_line(now->card, "lang", base::join(words, " "));
  if (std::ranges::find(words, "cpp") != words.end()) {
    card = with_cpp(with_cpp(card, "test", "doctest", now->project.test.set), "std", "c++20", now->project.std.set);
  } else {
    card = without_cpp(without_cpp(card, "std", "c++20"), "test", "doctest");
  }
  const bool other_main = words.front() != first_language(now->project);
  const bool own = now->kind == kOwnKind && !(other_main && of_language(*now, root));
  if (own && other_main) {  // of none of the kinds of the new one; without a command that builds it C++ is built by CMake
    if (words.front() == "cpp" && now->cfg.build_command.empty()) card = with_line(card, "build", "cmake-ninja");
    else if (now->project.build.set) card = with_line(card, "build", std::string(kOwnKind));
  }
  return whole(root, [&]() -> VoidResult {
    if (auto w = write_card(root, now->card, card); !w) return w;
    // The main language has its build, whatever stands beside it. The commands of another one before it go, whatever comes.
    const bool stays = own || (!now->kind.empty() && !other_main && now->project.lang.set);
    auto text = stays ? Result<std::string>(now->settings) : with_commands(*now, std::nullopt, {});
    if (!text) return std::unexpected(text.error());
    auto with_lang = project::set_config_value(*text, "project", "lang", base::join(words, " "));
    if (!with_lang) return fail("lang", "karkas.toml: [project] lang stands there in a way Karkas cannot change: " + with_lang.error().message);
    if (auto w = write_settings(root, now->settings, *with_lang); !w) return w;
    if (stays) return {};
    if (words.front() == "auto") return write_card(root, card, with_line(card, "build", ""));
    const auto found = found_build(root, words.front());
    return chosen(root, words.front(), found ? found->id : build_kinds(words.front()).front().id);
  });
}

}  // namespace kk::edit
