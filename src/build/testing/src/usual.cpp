#include "kk/build/usual.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/build/run.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

struct Word {
  std::string text;  // without its quotes
  std::size_t from, to;
};

// None: the command is more than one program with its words.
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
    if (c == quote) quote = 0;
    else if (quote == 0 && (c == '"' || c == '\'')) quote = c;
    else out.back().text += c;
  }
  if (quote != 0) return std::nullopt;
  return out;
}

// "/usr/bin/pytest", "Scripts\\pytest.exe" -> "pytest"
std::string program_of(const std::string& word) {
  auto name = word.substr(word.find_last_of("/\\") + 1);
  if (name.ends_with(".exe")) name.resize(name.size() - 4);
  return name;
}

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
    static constexpr std::array kWithValue{"--import", "--require", "-r", "--loader", "--experimental-loader", "--conditions", "-C", "--test-reporter", "--test-reporter-destination"};
    if (std::ranges::contains(kWithValue, w->text) && w + 1 != words.end()) {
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

}  // namespace

std::optional<UsualTests> usual_tests(const fs::path& root, const std::string& command, const std::vector<std::string>& langs) {
  static const std::vector<std::string> kPackage{"npm test", "npm run test", "npm t", "yarn test", "pnpm test"};
  const auto said = std::string(base::trim(command));
  const bool scripts = std::ranges::contains(langs, "javascript") || std::ranges::contains(langs, "typescript");
  const auto all = said.empty() && !scripts ? std::string() : said.empty() || std::ranges::contains(kPackage, said) ? test_script(root) : said;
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
