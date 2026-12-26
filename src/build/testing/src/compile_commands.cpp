#include "compile_commands.hpp"

#include <algorithm>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::build {

namespace {

// A shell-like split of a "command" entry: blanks separate, quotes group, a backslash escapes (on Windows only a
// quote: there it separates folders, C:\msys64\ucrt64\bin\g++.exe).
std::vector<std::string> split_command(const std::string& cmd) {
  std::vector<std::string> out;
  std::string cur;
  bool any = false;
  char quote = 0;
#ifdef _WIN32
  const std::string_view escaped = "\"";
#else
  const std::string_view escaped;  // any
#endif
  for (std::size_t i = 0; i < cmd.size(); ++i) {
    char c = cmd[i];
    if (c == '\\' && i + 1 < cmd.size() && quote != '\'' && (escaped.empty() || escaped.find(cmd[i + 1]) != std::string_view::npos)) {
      cur += cmd[++i];
      any = true;
    } else if (quote != 0) {
      if (c == quote) quote = 0;
      else cur += c;
    } else if (c == '"' || c == '\'') {
      quote = c;
      any = true;
    } else if (c == ' ' || c == '\t' || c == '\n') {
      if (any) out.push_back(cur);
      cur.clear();
      any = false;
    } else {
      cur += c;
      any = true;
    }
  }
  if (any) out.push_back(cur);
  return out;
}

}  // namespace

std::optional<fs::path> find_compile_commands(const fs::path& root, const project::Config& cfg) {
  std::vector<fs::path> cands;
  if (!cfg.compile_commands.empty()) cands.push_back(root / cfg.compile_commands);
  cands.push_back(root / "compile_commands.json");
  cands.push_back(root / cfg.build_dir / "compile_commands.json");
  std::error_code ec;
  std::vector<fs::path> under;
  if (fs::is_directory(root / cfg.build_dir, ec)) {
    for (const auto& e : fs::directory_iterator(root / cfg.build_dir, ec)) {
      if (e.is_directory(ec) && fs::is_regular_file(e.path() / "compile_commands.json", ec)) under.push_back(e.path() / "compile_commands.json");
    }
  }
  std::sort(under.begin(), under.end());
  cands.insert(cands.end(), under.begin(), under.end());
  for (const auto& c : cands) {
    if (fs::is_regular_file(c, ec)) return c;
  }
  return std::nullopt;
}

std::vector<std::string> split_words(const std::string& command) { return split_command(command); }

std::optional<CompileCommands> read_compile_commands(const fs::path& file) {
  const auto text = base::read_file(file);
  return text ? parse_compile_commands(*text) : std::nullopt;
}

std::optional<CompileCommands> parse_compile_commands(const std::string& text) {
  const auto j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_array()) return std::nullopt;
  // One entry per file; a multi-config build lists one per configuration: the release one is preferred
  // (the configuration a task usually asks to build without warnings).
  CompileCommands entries;
  std::set<fs::path> release;
  for (const auto& e : j) {
    if (!e.is_object() || !e.contains("file") || !e.contains("directory")) continue;
    fs::path dir = e["directory"].get<std::string>();
    fs::path of = e["file"].get<std::string>();
    if (of.is_relative()) of = dir / of;
    CompileCommand en{dir, {}};
    if (e.contains("arguments") && e["arguments"].is_array()) {
      for (const auto& a : e["arguments"]) en.argv.push_back(a.get<std::string>());
    } else if (e.contains("command") && e["command"].is_string()) {
      en.argv = split_command(e["command"].get<std::string>());
    }
    if (en.argv.empty()) continue;
    auto key = base::normalize(of);
    const bool is_release = e.contains("output") && e["output"].is_string() && base::contains(e["output"].get<std::string>(), "Release");
    // ninja names a file also for the search for modules before it is compiled.
    const bool at_last = entries.contains(key) && std::ranges::contains(en.argv, "-c") && !std::ranges::contains(entries.at(key).argv, "-c");
    if (!entries.contains(key) || at_last || (is_release && !release.contains(key))) {
      entries.insert_or_assign(key, std::move(en));
      if (is_release) release.insert(key);
    }
  }
  return entries;
}

std::vector<std::string> syntax_only(const std::vector<std::string>& argv) {
  std::vector<std::string> out;
  for (std::size_t i = 0; i < argv.size(); ++i) {
    const auto& a = argv[i];
    if (a == "-o" || a == "-MF" || a == "-MT" || a == "-MQ") {
      ++i;
      continue;
    }
    if (a == "-c" || a == "-MD" || a == "-MMD" || (a.starts_with("-o") && a.size() > 2)) continue;
    out.push_back(a);
  }
  out.emplace_back("-fsyntax-only");
  return out;
}

std::vector<std::string> syntax_only_like(const CompileCommand& like, const fs::path& its_file, const fs::path& file, const std::vector<fs::path>& includes) {
  std::vector<std::string> out;
  for (auto& a : syntax_only(like.argv)) {
    const fs::path p(a);
    if (!a.starts_with("-") && base::normalize(p.is_relative() ? like.dir / p : p) == its_file) continue;
    out.push_back(std::move(a));
  }
  for (const auto& i : includes) out.push_back("-I" + i.string());
  out.push_back(file.string());
  return out;
}

}  // namespace kk::build
