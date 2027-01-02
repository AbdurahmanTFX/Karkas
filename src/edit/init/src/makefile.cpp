#include "makefile.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <vector>

#include "kk/base/text.hpp"

namespace kk::edit {

namespace fs = std::filesystem;

namespace {

struct Rule {
  std::vector<std::string> names, needs, recipe;
};

// One line each, also of what goes on behind a backslash.
std::vector<std::string> whole_lines(const std::string& text) {
  std::vector<std::string> out;
  std::istringstream in(text);
  bool goes_on = false;
  for (std::string line; std::getline(in, line);) {
    if (line.ends_with('\r')) line.pop_back();
    const bool more = line.ends_with('\\');
    if (more) line.pop_back();
    if (goes_on) out.back() += " " + line;
    else out.push_back(line);
    goes_on = more;
  }
  return out;
}

bool special(std::string_view name) { return name.size() > 1 && name.front() == '.' && std::isupper(static_cast<unsigned char>(name[1])) != 0; }

struct Makefile {
  using Names = std::set<std::string>;  // the rules that were looked at: they may need each other, and a hundred may need the same one
  std::vector<Rule> rules;
  std::string goal;  // .DEFAULT_GOAL

  explicit Makefile(const std::string& text) {
    for (const auto& line : whole_lines(text)) {
      if (line.starts_with("\t") || line.starts_with(" ")) {  // a justfile has spaces
        if (!rules.empty()) rules.back().recipe.push_back(line);
        continue;
      }
      if (line.starts_with(".DEFAULT_GOAL")) goal = std::string(base::trim(line.substr(line.find('=') + 1)));
      const auto code = std::string_view(line).substr(0, line.find('#'));
      const auto colon = code.find(':');
      if (colon == std::string_view::npos || code.find('=') != std::string_view::npos) continue;  // a variable, one of the whole file or of a target
      Rule r;
      r.names = base::split_ws(code.substr(0, colon));
      auto rest = code.substr(code.find_first_not_of(':', colon) == std::string_view::npos ? code.size() : code.find_first_not_of(':', colon));
      if (const auto semicolon = rest.find(';'); semicolon != std::string_view::npos) {
        r.recipe.emplace_back(rest.substr(semicolon + 1));
        rest = rest.substr(0, semicolon);
      }
      r.needs = base::split_ws(rest);
      std::erase_if(r.names, special);
      if (!r.names.empty()) rules.push_back(std::move(r));
    }
  }

  // What bare `make` makes. A pattern is never it.
  [[nodiscard]] std::string first() const {
    if (!goal.empty()) return goal;
    for (const auto& r : rules) {
      if (r.names.front().find('%') == std::string::npos) return r.names.front();
    }
    return {};
  }

  // Seen to compile: by its own recipe, or it has none and something it needs does.
  [[nodiscard]] bool builds(const std::string& name) const {
    Names seen;
    return builds(name, seen);
  }
  // Something it starts goes out of this computer, or it starts what does not end by itself.
  [[nodiscard]] bool goes_out(const std::string& name) const {
    Names seen;
    return goes_out(name, seen);
  }

 private:
  bool builds(const std::string& name, Names& seen) const;
  bool goes_out(const std::string& name, Names& seen) const;
};

std::vector<std::string> parts_of(const std::string& line) { return base::split(base::replace_all(base::replace_all(line, "&&", ";"), "||", ";"), ';'); }

// A command of a recipe that makes a program out of code.
bool compiles(std::string_view command) {
  static const std::set<std::string, std::less<>> kCompilers = {"cc", "c++", "cl", "ld", "ar", "ccache", "distcc", "cmake", "meson", "ninja", "rustc", "javac", "kotlinc", "scalac", "swiftc", "ghc", "ocamlc", "ocamlopt", "tsc"};
  static const std::set<std::string, std::less<>> kBuilders = {"go", "cargo", "dotnet", "swift", "zig", "dune", "cabal", "stack", "nimble", "gradle", "./gradlew", "mvn", "./mvnw", "sbt", "mix", "npm"};
  static const std::set<std::string, std::less<>> kBuild = {"build", "compile", "assemble", "package"};
  auto words = base::split_ws(command);
  while (!words.empty() && !words.front().empty() && std::string_view("@-+").find(words.front().front()) != std::string_view::npos) {
    if (words.front().size() == 1) words.erase(words.begin());
    else words.front().erase(0, 1);
  }
  if (words.empty()) return false;
  const auto& program = words.front();
  for (const char* sign : {"$(CC", "${CC", "$(CXX", "${CXX", "$(LD", "${LD", "$(LINK", "${LINK", "$(COMPILE", "gcc", "g++", "clang"}) {
    if (base::contains(program, sign)) return true;
  }
  const auto name = std::filesystem::path(program).filename().string();
  if (kCompilers.contains(name)) return true;
  return (kBuilders.contains(program) || kBuilders.contains(name)) && std::ranges::any_of(words, [](const std::string& w) { return kBuild.contains(w); });
}

// It changes nothing by itself: a rule with nothing else only names what it needs.
bool says_only(std::string_view command) {
  auto t = base::trim(command);
  while (!t.empty() && std::string_view("@-+").find(t.front()) != std::string_view::npos) t.remove_prefix(1);
  const auto word = t.substr(0, t.find_first_of(" \t"));
  return word.empty() || word.starts_with("#") || word == "echo" || word == "printf" || word == "true" || word == ":" || word == "mkdir" || word == "$(info" || word == "$(MKDIR)";
}

// make knows by itself how these become a program.
bool is_code(const std::string& need) {
  for (const char* sign : {"$(OBJ", "${OBJ", "$(SRC", "${SRC", "$(SOURCES", "${SOURCES"}) {
    if (need.starts_with(sign)) return true;
  }
  const auto end = std::filesystem::path(need).extension().string();
  return end == ".o" || end == ".obj" || end == ".c" || end == ".cc" || end == ".cpp" || end == ".cxx";
}

// "deploy" in deploy, deploy-site and ./tools/deploy.sh, not in deploy.cpp.
bool has_part(const std::string& word, const std::set<std::string, std::less<>>& parts) {
  const fs::path file = fs::path(word).filename();
  const auto end = file.extension().string();
  if (!end.empty() && end != ".sh" && end != ".py" && end != ".js" && end != ".rb" && end != ".pl" && end != ".bat" && end != ".ps1") return false;
  const auto names = base::split(base::replace_all(file.stem().string(), "_", "-"), '-');
  return std::ranges::any_of(names, [&](const std::string& n) { return parts.contains(n); });
}

bool sends(std::string_view command) {
  static const std::set<std::string, std::less<>> kOut = {"scp", "sftp", "rsync", "ssh", "ftp", "lftp", "rclone", "aws", "gsutil", "kubectl", "terraform", "ansible", "twine", "sudo", "deploy", "upload", "publish", "push"};
  static const std::set<std::string, std::less<>> kGives = {"-T", "-F", "-d", "-X", "--data", "--data-binary", "--form", "--upload-file", "--request", "--post-file", "--post-data"};
  if (says_only(command)) return false;
  auto words = base::split_ws(base::replace_all(std::string(command), "|", " "));
  for (auto& w : words) {
    while (!w.empty() && std::string_view("@-+(\"'`").find(w.front()) != std::string_view::npos && !kGives.contains(w)) w.erase(0, 1);
    while (!w.empty() && std::string_view(")\"'`").find(w.back()) != std::string_view::npos) w.pop_back();
  }
  const bool over_net = std::ranges::any_of(words, [](const std::string& w) { return w == "curl" || w == "wget"; });
  return std::ranges::any_of(words, [&](const std::string& w) { return has_part(w, kOut) || (over_net && kGives.contains(w)); });
}

bool Makefile::goes_out(const std::string& name, Names& seen) const {
  static const std::set<std::string, std::less<>> kNames = {"run", "start", "serve", "watch", "dev", "deploy", "upload", "publish", "push", "release", "install", "uninstall"};
  if (!seen.insert(name).second) return false;
  if (has_part(name, kNames)) return true;
  for (const auto& r : rules) {
    if (std::ranges::find(r.names, name) == r.names.end()) continue;
    for (const auto& line : r.recipe) {
      if (std::ranges::any_of(parts_of(line), sends)) return true;
    }
    if (std::ranges::any_of(r.needs, [&](const std::string& n) { return goes_out(n, seen); })) return true;
  }
  return false;
}

bool Makefile::builds(const std::string& name, Names& seen) const {
  static const std::set<std::string, std::less<>> kOther = {"run", "start", "serve", "dev", "watch", "clean", "distclean", "test", "tests", "check", "lint", "format", "fmt", "doc", "docs", "html", "help",
                                                            "install", "uninstall", "setup", "deps", "deploy", "publish", "release", "push", "upload"};
  if (!seen.insert(name).second || kOther.contains(name.substr(0, name.find_first_of("-_.")))) return false;  // "deploy-site" deploys
  for (const auto& r : rules) {
    if (std::ranges::find(r.names, name) == r.names.end()) continue;
    bool only_says = true;
    for (const auto& line : r.recipe) {
      for (const auto& part : parts_of(line)) {
        if (compiles(part)) return true;
        only_says = only_says && says_only(part);
      }
    }
    if (!only_says) return false;
    if (std::ranges::any_of(r.needs, [&](const std::string& n) { return is_code(n) || builds(n, seen); })) return true;
  }
  return false;
}

}  // namespace

bool has_target(const std::string& text, const std::string& name) {
  for (const auto& line : whole_lines(text)) {
    if (!line.starts_with(name) && !line.starts_with("@" + name)) continue;
    const auto colon = line.find(':', name.size());
    if (colon == std::string::npos || line.substr(colon).starts_with(":=")) continue;
    const auto words = base::split_ws(line.substr(0, colon));
    if (std::ranges::any_of(words, [&](const std::string& w) { return w == name || w == "@" + name; })) return true;
  }
  return false;
}

std::string make_builds(const std::string& text) {
  const Makefile m(text);
  const auto first = m.first();
  if ((first == "all" || first == "build") && !m.goes_out(first)) return "make";
  for (const char* name : {"build", "all"}) {
    if (stays_here(text, name)) return std::string("make ") + name;
  }
  return m.builds(first) && !m.goes_out(first) ? "make" : "";
}

bool stays_here(const std::string& text, const std::string& name) { return has_target(text, name) && !Makefile(text).goes_out(name); }

bool compiles_cpp(const std::string& text) {
  for (const char* sign : {"$(CC)", "$(CXX)", "${CC}", "${CXX}", "$(LINK", "gcc", "g++", "clang", "c++", ".cpp", ".cc", ".cxx", ".c", ".o", "cmake", "meson"}) {
    if (base::contains(text, sign)) return true;
  }
  return false;
}

}  // namespace kk::edit
