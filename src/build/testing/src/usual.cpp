#include "kk/build/usual.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "commands.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/process.hpp"
#include "kk/base/templates.hpp"
#include "kk/base/text.hpp"
#include "kk/build/run.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

std::optional<std::vector<Word>> words_of(std::string_view command) {
  std::vector<Word> out;
  char quote = 0;
  bool open = false;
  for (std::size_t i = 0; i < command.size(); ++i) {
    const char c = command[i];
    if (quote == 0 && std::string_view("&|;<>()`\n").contains(c)) return std::nullopt;
    if (quote == 0 && (c == ' ' || c == '\t')) {
      open = false;
      continue;
    }
    if (!open) out.push_back({"", i, i});
    open = true;
    out.back().to = i + 1;
#ifndef _WIN32
    if (quote == 0 && command.substr(i).starts_with("\\'")) {  // as shell_quote writes a quote
      out.back().text += '\'';
      out.back().to = ++i + 1;
      continue;
    }
#endif
    if (c == quote) quote = 0;
    else if (quote == 0 && (c == '"' || c == '\'')) quote = c;
    else out.back().text += c;
  }
  if (quote != 0) return std::nullopt;
  return out;
}

std::string program_of(const std::string& word) {
  auto name = word.substr(word.find_last_of("/\\") + 1);
  if (name.ends_with(".exe")) name.resize(name.size() - 4);
  return name;
}

std::string quoted(const std::string& word) {
#ifdef _WIN32
  return shell_quote(word) == word ? word : "\"" + word + "\"";  // cmd.exe has no other quotes
#else
  return shell_quote(word);
#endif
}

namespace {

// The options whose value stands behind a blank: it is no file of tests.
constexpr std::array kNodeValues{"--import", "--require", "-r", "--loader", "--experimental-loader", "--conditions", "-C", "--env-file", "--test-reporter",
                                 "--test-reporter-destination", "--test-name-pattern", "--test-skip-pattern", "--test-timeout", "--test-concurrency",
                                 "--test-shard", "--test-isolation"};
constexpr std::array kPytestValues{"-c", "-k", "-m", "-n", "-o", "-p", "-r", "-W", "--rootdir", "--confcutdir", "--ignore", "--ignore-glob", "--deselect",
                                   "--basetemp", "--junitxml", "--junit-xml", "--cov", "--cov-config", "--cov-report", "--log-file", "--import-mode", "--tb",
                                   "--maxfail", "--durations", "--override-ini", "--dist"};

constexpr std::array kGoValues{"-run", "-skip", "-list", "-bench", "-benchtime", "-count", "-timeout", "-parallel", "-cpu", "-shuffle", "-tags", "-p", "-mod", "-C",
                               "-ldflags", "-gcflags", "-exec", "-vet", "-o", "-coverprofile", "-covermode", "-coverpkg", "-outputdir", "-fuzz", "-fuzztime"};

// The Python a project brings, else the one of the machine.
std::string own_python(const fs::path& root) {
  std::error_code ec;
  for (const char* at : {".venv/bin/python", "venv/bin/python", ".venv/Scripts/python.exe", "venv/Scripts/python.exe"}) {
    if (fs::exists(root / at, ec)) return shell_quote((root / at).generic_string());
  }
  return base::find_in_path("python3") != "python3" ? "python3" : "python";
}

// The copy the tests run in has no .venv: a path is the one of the project itself.
std::string absolute(const fs::path& root, const std::string& program) {
  std::error_code ec;
  if (!base::contains(program, "/") && !base::contains(program, "\\")) return program;
  const fs::path p(program);
  return p.is_relative() && fs::exists(root / p, ec) ? shell_quote((root / p).generic_string()) : shell_quote(program);
}

std::optional<UsualTests> by_python(const fs::path& root, const std::string& command, const std::vector<Word>& words) {
  UsualTests out{"python_tests.py", "", ""};
  for (std::size_t i = 0; i < words.size(); ++i) {
    const auto name = program_of(words[i].text);
    const bool module = i > 0 && words[i - 1].text == "-m";
    if (name != "pytest" && name != "py.test" && !(name == "unittest" && module)) continue;
    if (name != "unittest") out.args = std::string(base::trim(std::string_view(command).substr(words[i].to)));
    const auto last = module ? i - 1 : i;  // the words before what is asked for
    if (module) {
      if (last == 0 || !program_of(words[last - 1].text).starts_with("py")) return std::nullopt;
      out.program = command.substr(0, words[last - 1].from) + absolute(root, words[last - 1].text);
      return out;
    }
    const auto dir = words[i].text.find_last_of("/\\");
    const bool prefix = std::ranges::any_of(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(last), [](const Word& w) { return !base::contains(w.text, "="); });
    const auto python = dir != std::string::npos ? absolute(root, words[i].text.substr(0, dir + 1) + (words[i].text.ends_with(".exe") ? "python.exe" : "python")) : prefix ? "python" : own_python(root);
    out.program = command.substr(0, words[i].from) + python;
    return out;
  }
  return std::nullopt;
}

std::optional<UsualTests> by_node(const std::string& command, const std::vector<Word>& words) {
  const auto node = std::ranges::find_if(words, [](const Word& w) { return program_of(w.text) == "node"; });
  if (node == words.end() || std::ranges::none_of(node, words.end(), [](const Word& w) { return w.text == "--test"; })) return std::nullopt;
  UsualTests out{"node_tests.mjs", command.substr(0, node->to), ""};
  for (auto w = node + 1; w != words.end(); ++w) {
    const auto as_written = std::string_view(command).substr(w->from, w->to - w->from);
    if (!w->text.starts_with("-")) {
      out.args += (out.args.empty() ? "" : " ") + std::string(as_written);
      continue;
    }
    // How it is told and what is counted is not the project's here.
    const bool ours = w->text == "--test" || w->text == "--watch" || w->text.starts_with("--test-reporter") || w->text.contains("coverage");
    if (!ours) out.program += " " + std::string(as_written);
    if (std::ranges::contains(kNodeValues, w->text) && w + 1 != words.end()) {
      ++w;
      if (!ours) out.program += " " + command.substr(w->from, w->to - w->from);
    }
  }
  return out;
}

// What `npm test` runs.
std::string test_script(const fs::path& root) {
  const auto text = base::read_file(root / "package.json");
  const auto j = text ? json::parse(*text, nullptr, false) : json();
  if (!j.is_object() || !j.contains("scripts") || !j["scripts"].is_object()) return {};
  const auto& s = j["scripts"];
  return s.contains("test") && s["test"].is_string() ? s["test"].get<std::string>() : std::string();
}

bool of_package(const std::string& said) {
  static constexpr std::array kPackage{"npm test", "npm run test", "npm t", "yarn test", "pnpm test"};
  return std::ranges::contains(kPackage, said);
}

// The words of `all` from `first` on, as they are written, without those that say which tests are meant.
std::string options_of(const std::string& all, const std::vector<Word>& words, std::size_t first, std::span<const char* const> with_value,
                       const std::function<bool(const std::string&)>& names_tests) {
  std::string out;
  for (auto i = first; i < words.size(); ++i) {
    const bool value = i > first && std::ranges::contains(with_value, words[i - 1].text);
    if (!value && !words[i].text.starts_with("-") && names_tests(words[i].text)) continue;
    out += " " + all.substr(words[i].from, words[i].to - words[i].from);
  }
  return out;
}

// The script that runs plain tests of Python, written beside the project's other files of Karkas.
std::string plain_python(const fs::path& root, const UsualTests& usual, const std::string& args) {
  const auto script = base::templates::get("evidence/" + usual.script);
  if (!script) return {};
  const auto at = (fs::path(".karkas") / "cache" / usual.script).generic_string();
  if (const auto have = base::read_file(root / at); !have || *have != *script) {
    if (!base::write_file(root / at, std::string(*script))) return {};
  }
  return usual.program + " " + at + " all" + (args.empty() ? "" : " " + args);
}

}  // namespace

bool ends_in_ctest(const std::string& command) {
  const auto at = command.rfind("&&");
  const auto words = words_of(at == std::string::npos ? command : command.substr(at + 2));
  if (!words) return false;
  const auto first = std::ranges::find_if(*words, [](const Word& w) { return !base::contains(w.text, "="); });  // NAME=value goes before it
  return first != words->end() && program_of(first->text) == "ctest";
}

namespace {

// The programs a shell starts for this text, each with its words. What is in quotes is one word; where the output goes and the words of the
// shell itself ("if", "(", "!") are left out.
std::vector<std::vector<std::string>> programs_in(std::string_view text) {
  static constexpr std::array kShell{"if", "then", "else", "elif", "fi", "while", "until", "do", "done", "!", "{", "}", "time", "exec"};
  std::vector<std::vector<std::string>> out(1);
  std::string word;
  bool open = false, target = false;  // target: the word is where the output goes
  const auto end_word = [&] {
    if (open && !target && !(out.back().empty() && std::ranges::contains(kShell, word))) out.back().push_back(word);
    if (open) target = false;
    word.clear();
    open = false;
  };
  char quote = 0;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (quote != 0) {
      if (c == quote) quote = 0;
      else word += c;
    } else if (c == '"' || c == '\'') {
      quote = c;
      open = true;
#ifndef _WIN32
    } else if (c == '\\' && i + 1 < text.size()) {
      word += text[++i];
      open = true;
#endif
    } else if (c == '>' || c == '<' || (c == '&' && text.substr(i).starts_with("&>"))) {  // 2>&1, &> log.txt
      if (std::ranges::all_of(word, [](char d) { return d >= '0' && d <= '9'; })) word.clear(), open = false;
      end_word();
      while (i + 1 < text.size() && std::string_view("<>&").contains(text[i + 1])) ++i;
      target = true;
    } else if (std::string_view("&|;()`\n").contains(c)) {
      end_word();
      target = false;
      out.emplace_back();
    } else if (c == ' ' || c == '\t' || c == '\r') {
      end_word();
    } else {
      word += c;
      open = true;
    }
  }
  end_word();
  for (auto& words : out) words.erase(words.begin(), std::ranges::find_if(words, [](const std::string& w) { return !base::contains(w, "="); }));  // NAME=value goes before it
  std::erase_if(out, [](const auto& words) { return words.empty(); });
  return out;
}

std::string lower_name(const std::string& word) {
  auto name = base::to_lower(program_of(word));
  std::erase_if(name, [](char c) { return c == '$' || c == '{' || c == '}'; });
  return name;
}

bool is_ctest(const std::string& word) {
  const auto name = lower_name(word);
  return name == "ctest" || name == "ctest3";
}

// pytest, tests.sh, run_checks.py, test:unit
bool speaks_of_tests(const std::string& word) {
  static constexpr std::array kRunners{"tox", "nox", "prove", "rspec", "mocha", "trial", "busted", "bats", "just"};
  const auto name = lower_name(word);
  return base::contains(name, "test") || base::contains(name, "check") || std::ranges::contains(kRunners, name);
}

// A file with a first line for the shell, or with the ending of a script: a program somebody built is none.
bool is_script(const fs::path& p) {
  static constexpr std::array kEndings{".sh", ".bash", ".zsh", ".py", ".js", ".mjs", ".ts", ".rb", ".pl", ".bat", ".cmd", ".ps1"};
  if (std::ranges::contains(kEndings, base::to_lower(p.extension().string()))) return true;
  std::error_code ec;
  if (!fs::is_regular_file(p, ec)) return false;
  std::array<char, 2> begins{};
  std::ifstream in(p, std::ios::binary);
  return in.read(begins.data(), begins.size()) && begins[0] == '#' && begins[1] == '!';
}

// The words that name what make, ninja and cmake --build make.
std::vector<std::string> targets_of(const std::string& program, const std::vector<std::string>& words) {
  static constexpr std::array kValues{"-C", "-f", "-I", "-o", "-W", "-k", "-l", "-d", "-t", "--directory", "--file"};
  std::vector<std::string> out;
  bool named = program != "cmake";  // there they stand behind --target
  for (std::size_t i = 1; i < words.size(); ++i) {
    const auto& w = words[i];
    if (program == "cmake" && (w == "--target" || w == "-t" || w == "--")) named = true;
    else if (w.starts_with("-")) {
      if (program == "cmake") named = false;
      else if (std::ranges::contains(kValues, w)) ++i;
    } else if (named && !base::contains(w, "=")) {
      out.push_back(w);
    }
  }
  return out;
}

enum class Starts { Nothing, CTest, Others };  // tests of ctest; tests somebody else runs, or nobody can say which

// What the programs of a command run. Most run no tests (date, cp, a script that makes a file): those that do say it by a name. Taken for ctest
// wrongly the tests of other languages run twice, missed they would pass without a run.
Starts starts(const fs::path& root, std::string_view command, fs::path dir) {
  static constexpr std::array kBefore{"timeout", "nice", "env", "nohup", "stdbuf", "ionice", "time", "command", "exec", "xvfb-run", "setsid", "sudo"};
  static constexpr std::array kShells{"sh", "bash", "zsh", "dash", "ksh"};
  static constexpr std::array kCallOthers{"docker", "podman", "nix", "nix-shell", "conda", "mamba", "micromamba", "wine", "flatpak", "distrobox"};
  static constexpr std::array kMakes{"make", "gmake", "mingw32-make", "ninja", "ninja-build", "nmake", "jom"};
  static constexpr std::array kNamesFiles{"echo", "printf", "cat", "tee", "head", "tail", "grep", "egrep", "sed", "awk", "tr", "sort", "wc", "find", "ls", "cp", "mv", "ln", "rm", "mkdir", "rmdir", "touch", "chmod",
                                          "test", "[", "[[", "true", "false", "exit", "export", "set", "unset", "trap", "sleep", "popd", "for", "case", "esac", "pip", "pip3", "git", "tar", "unzip", "curl", "wget", "#"};
  static constexpr std::array kInterpreters{"python", "python3", "py", "node", "perl", "ruby", "php", "lua"};
  bool any = false;
  for (auto words : programs_in(command)) {
    while (!words.empty() && std::ranges::contains(kBefore, program_of(words.front()))) {
      words.erase(words.begin());
      const auto of_it = [](const std::string& w) { return w.starts_with("-") || base::contains(w, "=") || (!w.empty() && w[0] >= '0' && w[0] <= '9'); };
      words.erase(words.begin(), std::ranges::find_if_not(words, of_it));
    }
    if (words.empty()) continue;
    const auto program = lower_name(words.front());
    const auto is_option = [](const std::string& w) { return w.starts_with("-"); };
    const auto rest = std::span(words).subspan(1);
    if (is_ctest(words.front())) {
      any = true;
    } else if (program == "cd" || program == "pushd") {
      if (words.size() > 1) dir = (dir / words[1]).lexically_normal();
    } else if (std::ranges::contains(kShells, program)) {
      for (std::size_t i = 1; i < words.size(); ++i) {
        if (words[i] == "-o") {
          ++i;
        } else if (is_option(words[i])) {
          if (words[i].starts_with("--") || !words[i].contains('c') || i + 1 == words.size()) continue;
          auto text = i + 1;
          while (text + 1 < words.size() && is_option(words[text])) text += words[text] == "-o" ? 2 : 1;  // bash -c -e "..."
          const auto inner = starts(root, words[text], dir);
          if (inner == Starts::Others) return inner;
          any = any || inner == Starts::CTest;
          break;
        } else {
          if (speaks_of_tests(words[i])) return Starts::Others;
          break;
        }
      }
    } else if (std::ranges::contains(kCallOthers, program)) {
      if (std::ranges::any_of(rest, is_ctest)) any = true;
      else if (std::ranges::any_of(rest, speaks_of_tests)) return Starts::Others;
    } else if (program == "cmake" && std::ranges::any_of(rest, [](const std::string& w) { return w == "-E" || w == "-P" || w == "--workflow"; })) {
      const bool script = std::ranges::contains(rest, "-P");
      if (script && std::ranges::any_of(rest, speaks_of_tests)) return Starts::Others;
      any = any || (!script && (std::ranges::contains(rest, "--workflow") || std::ranges::any_of(rest, is_ctest)));
    } else if (const bool makes = std::ranges::contains(kMakes, program); makes || program == "cmake") {
      auto in = root / dir;
      for (std::size_t i = 1; makes && i < words.size(); ++i) {
        if ((words[i] == "-C" || words[i] == "--directory") && i + 1 < words.size()) in /= words[i + 1];
        else if (words[i].starts_with("-C")) in /= words[i].substr(2);
      }
      std::error_code ec;
      const auto there = [&](const char* name) { return fs::exists(in / name, ec); };
      const bool own = makes && !there("CMakeCache.txt") && (there("Makefile") || there("makefile") || there("GNUmakefile") || there("build.ninja"));
      const bool may_check = program == "cmake" || program.starts_with("ninja");  // make check is what configure wrote
      for (const auto& t : targets_of(program, words)) {
        if (!own && (t == "test" || t == "RUN_TESTS" || (t == "check" && may_check))) any = true;
        else if (speaks_of_tests(t)) return Starts::Others;
      }
    } else if (std::ranges::contains(kInterpreters, program)) {
      const auto first = std::ranges::find_if_not(rest, is_option);  // the script, or the module behind -m
      if (first != rest.end() && (speaks_of_tests(*first) || *first == "coverage") && !std::ranges::contains(std::span(rest.begin(), first), "-c")) return Starts::Others;
    } else if (base::contains(words.front(), "/") || base::contains(words.front(), "\\")) {
      if (speaks_of_tests(words.front()) && is_script(root / dir / words.front())) return Starts::Others;
    } else if (!std::ranges::contains(kNamesFiles, program)) {
      if (std::ranges::any_of(words, [&](const std::string& w) { return !is_option(w) && speaks_of_tests(w); })) return Starts::Others;
    }
  }
  return any ? Starts::CTest : Starts::Nothing;
}

}  // namespace

bool only_ctest(const fs::path& root, const std::string& command) { return starts(root, command, {}) == Starts::CTest; }

bool names_test(const std::string& path) {
  const auto name = base::to_lower(fs::path(path).filename().string());
  const auto stem = fs::path(name).stem().string();
  if (name.ends_with(".py")) return stem.starts_with("test_") || stem.ends_with("_test");
  return base::contains(name, ".test.") || base::contains(name, ".spec.") || stem == "test" || stem.starts_with("test-") || stem.starts_with("test_") ||
         stem.ends_with("-test") || stem.ends_with("_test");
}

bool no_pytest(const std::string& command, const base::RunResult& r) {
  if (r.ok() || !r.cut.empty() || !base::contains(command, "pytest")) return false;
  if (r.exit_code == 127 || r.exit_code == 9009 || base::contains(r.output, "No module named pytest")) return true;
  return r.exit_code == 1 && base::trim(command).starts_with("pytest") && base::find_in_path("pytest") == "pytest";
}

void modules_from_root(const fs::path& root, const std::string& command, std::map<std::string, std::string>& env) {
  if (!base::trim(command).starts_with("pytest")) return;
  const char* had = std::getenv("PYTHONPATH");
  env["PYTHONPATH"] = root.string() + (had == nullptr || *had == '\0' ? "" : base::path_list_separator() + std::string(had));
}

std::string without_pytest(const fs::path& root, const std::string& command) {
  const auto usual = usual_tests(root, command, {});
  return usual && usual->script == "python_tests.py" ? plain_python(root, *usual, usual->args) : std::string();
}

std::string tests_in(const fs::path& root, const std::string& command, const std::vector<std::string>& files) {
  const auto said = std::string(base::trim(command));
  const auto all = of_package(said) ? test_script(root) : said;
  const auto words = words_of(all);
  if (!words) return {};
  if (words->size() > 1 && program_of(words->front().text) == "go" && (*words)[1].text == "test") {  // by packages, which are folders
    std::set<std::string> folders;
    for (const auto& f : files) folders.insert(quoted("./" + fs::path(f).parent_path().generic_string()));
    return all.substr(0, (*words)[1].to) + options_of(all, *words, 2, kGoValues, [](const std::string&) { return true; }) + " " +
           base::join(std::vector<std::string>(folders.begin(), folders.end()), " ");
  }
  const auto usual = usual_tests(root, all, {});
  if (!usual) return {};
  std::string named;
  for (const auto& f : files) named += (named.empty() ? "" : " ") + quoted(f);
  if (usual->script == "node_tests.mjs") {
    const auto node = std::ranges::find_if(*words, [](const Word& w) { return program_of(w.text) == "node"; });
    const auto first = static_cast<std::size_t>(node - words->begin()) + 1;
    return all.substr(0, node->to) + options_of(all, *words, first, kNodeValues, [](const std::string&) { return true; }) + " " + named;
  }
  const auto pytest = std::ranges::find_if(*words, [](const Word& w) { return program_of(w.text) == "pytest" || program_of(w.text) == "py.test"; });
  if (pytest == words->end()) return plain_python(root, *usual, named);
  if (std::ranges::any_of(*words, [](const Word& w) { return w.text == "--pyargs"; })) return {};  // the tests of a package, wherever it lies
  const auto first = static_cast<std::size_t>(pytest - words->begin()) + 1;
  const auto names_tests = [&](const std::string& word) {
    std::error_code ec;
    return word.find_first_of("*?[") != std::string::npos || fs::exists(root / word.substr(0, word.find("::")), ec);
  };
  return all.substr(0, pytest->to) + options_of(all, *words, first, kPytestValues, names_tests) + " " + named;
}

std::optional<UsualTests> usual_tests(const fs::path& root, const std::string& command, const std::vector<std::string>& langs) {
  const auto said = std::string(base::trim(command));
  const bool scripts = std::ranges::contains(langs, "javascript") || std::ranges::contains(langs, "typescript");
  const auto all = said.empty() && !scripts ? std::string() : said.empty() || of_package(said) ? test_script(root) : said;
  if (!all.empty()) {
    const auto words = words_of(all);
    if (!words) return std::nullopt;
    if (auto p = by_python(root, all, *words)) return p;
    return by_node(all, *words);
  }
  if (!said.empty()) return std::nullopt;
  if (std::ranges::contains(langs, "python")) return UsualTests{"python_tests.py", own_python(root), ""};
  if (scripts) return UsualTests{"node_tests.mjs", "node", ""};
  return std::nullopt;
}

}  // namespace kk::build
