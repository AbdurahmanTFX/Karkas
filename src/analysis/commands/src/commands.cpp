#include "kk/analysis/commands.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

#include "entries.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"

namespace kk::analysis {

namespace fs = std::filesystem;

std::optional<fs::path> find_compile_commands(const fs::path& root, const project::Config& cfg) {
  std::vector<fs::path> cands;
  if (!cfg.compile_commands.empty()) cands.push_back(root / cfg.compile_commands);
  cands.push_back(root / "compile_commands.json");
  cands.push_back(root / cfg.build_dir / "compile_commands.json");
  std::error_code ec;
  std::vector<std::pair<fs::file_time_type, fs::path>> under;
  if (fs::is_directory(root / cfg.build_dir, ec)) {
    for (auto it = fs::directory_iterator(root / cfg.build_dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
      std::error_code fec;
      if (it->is_directory(fec) && fs::is_regular_file(it->path() / "compile_commands.json", fec)) {
        under.emplace_back(fs::last_write_time(it->path() / "compile_commands.json", fec), it->path() / "compile_commands.json");
      }
    }
  }
  // Of several builds the last one: the others may be from before a folder moved.
  std::ranges::sort(under, [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
  for (auto& u : under) cands.push_back(std::move(u.second));
  for (const auto& c : cands) {
    if (fs::is_regular_file(c, ec)) return c;
  }
  return std::nullopt;
}

// On Windows a backslash escapes only a quote: there it separates folders, C:\msys64\ucrt64\bin\g++.exe.
std::vector<std::string> split_words(const std::string& command) {
  std::vector<std::string> out;
  std::string cur;
  bool any = false;
  char quote = 0;
#ifdef _WIN32
  const std::string_view escaped = "\"";
#else
  const std::string_view escaped;  // any
#endif
  for (std::size_t i = 0; i < command.size(); ++i) {
    const char c = command[i];
    if (c == '\\' && i + 1 < command.size() && quote != '\'' && (escaped.empty() || escaped.contains(command[i + 1]))) {
      cur += command[++i];
      any = true;
    } else if (quote != 0) {
      if (c == quote) quote = 0;
      else cur += c;
    } else if (c == '"' || c == '\'') {
      quote = c;
      any = true;
    } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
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

std::optional<std::vector<Entry>> entries_of(const std::string& text) {
  const auto j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_array()) return std::nullopt;
  const auto said = [](const nlohmann::json& e, const char* key) {
    const auto it = e.find(key);
    return it != e.end() && it->is_string() ? it->get<std::string>() : std::string();
  };
  std::vector<Entry> out;
  for (const auto& e : j) {
    if (!e.is_object()) continue;
    const fs::path dir = said(e, "directory");
    fs::path of = said(e, "file");
    if (dir.empty() || of.empty()) continue;
    if (of.is_relative()) of = dir / of;
    Entry en{std::move(of), {dir, {}}, base::contains(said(e, "output"), "Release")};
    if (const auto args = e.find("arguments"); args != e.end() && args->is_array()) {
      for (const auto& a : *args) {
        if (a.is_string()) en.command.argv.push_back(a.get<std::string>());
      }
    } else {
      en.command.argv = split_words(said(e, "command"));
    }
    if (!en.command.argv.empty()) out.push_back(std::move(en));
  }
  return out;
}

std::optional<CompileCommands> read_compile_commands(const fs::path& file) {
  const auto text = base::read_file(file);
  return text ? parse_compile_commands(*text) : std::nullopt;
}

std::optional<CompileCommands> parse_compile_commands(const std::string& text) {
  auto entries = entries_of(text);
  if (!entries) return std::nullopt;
  // A multi-config build lists a file once per configuration: the release one is preferred (the configuration a task usually asks to build
  // without warnings).
  CompileCommands out;
  std::set<fs::path> release;
  for (auto& e : *entries) {
    const auto key = base::normalize(e.file);
    // ninja names a file also for the search for modules before it is compiled.
    const bool at_last = out.contains(key) && std::ranges::contains(e.command.argv, "-c") && !std::ranges::contains(out.at(key).argv, "-c");
    if (!out.contains(key) || at_last || (e.release && !release.contains(key))) {
      out.insert_or_assign(key, std::move(e.command));
      if (e.release) release.insert(key);
    }
  }
  return out;
}

namespace {

// "x86_64-w64-mingw32-g++-13.exe" -> "x86_64-w64-mingw32-g++-13"
std::string program(const std::string& word) {
  auto name = base::to_lower(word.substr(word.find_last_of("/\\") + 1));
  if (name.ends_with(".exe")) name.resize(name.size() - 4);
  return name;
}

std::string language(const std::string& x) {
  if (x.contains("c++") || x == "cuda" || x == "hip") return "cpp";
  return x.starts_with("c") || x.starts_with("objective-c") ? "c" : "";
}

// The words behind "@file", which stands for what is in the file. It may name others, and itself.
void add_words(const fs::path& dir, const std::vector<std::string>& argv, int depth, std::vector<std::string>& out) {
  constexpr int kDeepest = 8;
  for (const auto& a : argv) {
    const auto text = a.size() > 1 && a[0] == '@' && depth < kDeepest ? text_at(dir / a.substr(1)) : std::nullopt;
    if (!text) out.push_back(a);
    else add_words(dir, split_words(*text), depth + 1, out);
  }
}

// --include-directory=folder is -Ifolder
std::string in_short(const std::string& word) {
  if (!word.starts_with("--")) return word;
  static constexpr std::array<std::pair<std::string_view, std::string_view>, 5> kLong{
      {{"--include-directory-after", "-idirafter"}, {"--include-directory", "-I"}, {"--define-macro", "-D"}, {"--undefine-macro", "-U"}, {"--language", "-x"}}};
  const auto eq = std::min(word.find('='), word.size());
  for (const auto& [as, is] : kLong) {
    if (std::string_view(word).substr(0, eq) == as) return std::string(is) + word.substr(std::min(eq + 1, word.size()));
  }
  return word;
}

}  // namespace

std::string language_by_name(const fs::path& file) {
  const auto ext = file.extension().string();
  static const std::set<std::string> kCpp = {".cc", ".cp", ".cpp", ".cxx", ".c++", ".hpp", ".hh", ".hp", ".hxx", ".h++", ".ipp", ".tpp", ".tcc", ".ixx", ".cppm", ".mm", ".cu", ".ii"};
  if (ext == ".C" || ext == ".H" || kCpp.contains(base::to_lower(ext))) return "cpp";
  return ext == ".c" ? "c" : "";
}

std::optional<std::string> text_at(const fs::path& p) {
  constexpr std::uintmax_t kMost = 16 << 20;
  std::error_code ec;
  if (!fs::is_regular_file(p, ec) || fs::file_size(p, ec) > kMost || ec) return std::nullopt;
  auto text = base::read_file(p);
  return text ? std::optional(std::move(*text)) : std::nullopt;
}

const fs::path& Places::at(const fs::path& p) {
  const auto [it, fresh] = known_.try_emplace(p.string());
  if (fresh) it->second = base::normalize(p);
  return it->second;
}

Told told_by(const CompileCommand& command, const fs::path& file) {
  Places places;
  return told_by(command, file, places);
}

Told told_by(const CompileCommand& command, const fs::path& file, Places& places) {
  Told out;
  std::vector<std::string> argv;
  add_words(command.dir, command.argv, 0, argv);
  static const std::set<std::string> kBefore = {"ccache", "sccache", "distcc", "icecc", "buildcache", "env", "time", "nice"};
  std::size_t at = 0;
  const auto sets_a_variable = [](const std::string& w) { return w.find('=') < w.find_first_of("/\\-"); };  // CCACHE_DIR=/tmp/c ccache g++
  while (at < argv.size() && (kBefore.contains(program(argv[at])) || sets_a_variable(argv[at]))) ++at;
  if (at == argv.size()) return out;
  const auto compiler = program(argv[at]);
  const bool msvc = compiler == "cl" || compiler == "clang-cl" || compiler == "icl";
  const auto place = [&](const std::string& p) { return places.at(fs::path(p).is_relative() ? command.dir / p : fs::path(p)); };
  std::vector<fs::path> system, after;
  std::string x, standard;
  const auto define = [&](const std::string& said) {
    const auto eq = said.find('=');
    const auto name = said.substr(0, eq);
    if (name.empty() || name.contains('(')) return;
    out.undefined.erase(name);
    out.macros[name] = eq == std::string::npos ? "1" : said.substr(eq + 1);
  };
  const auto undefine = [&](const std::string& name) {
    out.macros.erase(name);
    out.undefined.insert(name);
  };
  for (auto i = at + 1; i < argv.size(); ++i) {
    auto a = in_short(argv[i]);
    if (msvc && a.size() > 1 && a[0] == '/') a[0] = '-';
    // -Ifolder and -I folder
    const auto value = [&](std::string_view option) -> std::optional<std::string> {
      if (!a.starts_with(option)) return std::nullopt;
      if (a.size() > option.size()) return a.substr(option.size());
      return i + 1 < argv.size() ? std::optional(argv[++i]) : std::nullopt;
    };
    if (msvc && (a == "-TP" || a == "-TC")) {
      x = a == "-TP" ? "c++" : "c";
    } else if (msvc && (a.starts_with("-Tp") || a.starts_with("-Tc"))) {
      x = a[2] == 'p' ? "c++" : "c";
    } else if (msvc && a.starts_with("-external:I")) {
      if (const auto v = value("-external:I")) system.push_back(place(*v));
    } else if (msvc && a.starts_with("-FI")) {
      if (const auto v = value("-FI")) out.forced.push_back(place(*v));
    } else if (a == "-o" || a == "-MF" || a == "-MT" || a == "-MQ" || a == "-arch" || a == "-isysroot" || a == "-Xclang" || a == "-target") {
      ++i;
    } else if (a.starts_with("-isystem")) {
      if (const auto v = value("-isystem")) system.push_back(place(*v));
    } else if (a.starts_with("-iquote")) {
      if (const auto v = value("-iquote")) out.quoted.push_back(place(*v));
    } else if (a.starts_with("-idirafter")) {
      if (const auto v = value("-idirafter")) after.push_back(place(*v));
    } else if (a == "-include" || a == "-imacros") {
      if (i + 1 < argv.size()) out.forced.push_back(place(argv[++i]));
    } else if (a.starts_with("-I")) {
      if (const auto v = value("-I"); v && *v != "-") out.folders.push_back(place(*v));
    } else if (a.starts_with("-D")) {
      if (const auto v = value("-D")) define(*v);
    } else if (a.starts_with("-U")) {
      if (const auto v = value("-U")) undefine(*v);
    } else if (a.starts_with("-x") && !msvc) {
      if (const auto v = value("-x"); v && *v != "none") x = *v;
    } else if (a.starts_with("-std=") || a.starts_with("-std:")) {
      standard = a.substr(5);
    } else if (a == "--driver-mode=g++") {
      x = x.empty() ? "c++" : x;
    }
  }
  if (!msvc) std::erase_if(out.folders, [&](const fs::path& f) { return std::ranges::contains(system, f); });  // GCC and Clang leave such a -I out
  out.folders.insert(out.folders.end(), system.begin(), system.end());
  out.folders.insert(out.folders.end(), after.begin(), after.end());
  const auto ext = file.extension();
  const auto name = ext == ".m" || ext == ".i" ? std::string("c") : language_by_name(file);
  if (!x.empty()) out.lang = language(x);
  else if (compiler.contains("++") || compiler.contains("nvcc")) out.lang = file.extension() == ".m" ? "c" : "cpp";  // g++ takes ring.c for C++
  else if (!name.empty()) out.lang = name;
  else if (!standard.empty()) out.lang = standard.contains("++") ? "cpp" : "c";
  return out;
}

namespace {

// What stands in a comment or in a text over several lines, R"(...)", is no include: behind such a one the next line begins where this says.
std::size_t behind_text(std::string_view text, std::size_t from) {
  const auto part = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
  for (auto i = from; i < text.size(); ++i) {
    const char c = text[i];
    if (c == '\n') return i + 1;
    const char next = i + 1 < text.size() ? text[i + 1] : '\0';
    if (c == '/' && next == '*') {
      const auto end = text.find("*/", i + 2);
      if (end == std::string_view::npos) return text.size();
      if (text.substr(i, end - i).contains('\n')) return end + 2;
      i = end + 1;
    } else if (c == '/' && next == '/') {
      return std::min(text.find('\n', i), text.size() - 1) + 1;
    } else if (c == '"' && i > from && text[i - 1] == 'R') {
      const auto open = text.find('(', i);
      if (open == std::string_view::npos) continue;
      const auto end = text.find(")" + std::string(text.substr(i + 1, open - i - 1)) + "\"", open);
      if (end != std::string_view::npos) i = end + open - i;  // at the quote
    } else if (c == '"' || (c == '\'' && (i == from || !part(text[i - 1])))) {
      auto end = i + 1;
      while (end < text.size() && text[end] != c && text[end] != '\n') end += text[end] == '\\' ? 2 : 1;
      if (end < text.size() && text[end] == c) i = end;
    }
  }
  return text.size();
}

}  // namespace

std::vector<std::string> includes_in(std::string_view text) {
  std::vector<std::string> out;
  const auto blank = [](std::string_view s) { return s.substr(std::min(s.find_first_not_of(" \t"), s.size())); };
  for (std::size_t from = 0; from < text.size();) {
    const auto end = std::min(text.find('\n', from), text.size());
    auto line = blank(text.substr(from, end - from));
    const bool include = line.starts_with("#") && blank(line.substr(1)).starts_with("include");
    const auto opens = include ? text.find_first_of("\"<", from) : end;  // "a/*.h" begins no comment
    const auto closes = opens < end ? text.find(text[opens] == '<' ? '>' : '"', opens + 1) : end;
    from = behind_text(text, closes < end ? closes + 1 : from);
    if (!include) continue;
    line = blank(line.substr(1));
    line.remove_prefix(line.starts_with("include_next") ? 12 : 7);
    line = blank(line);
    if (line.empty()) continue;
    if (line[0] == '"' || line[0] == '<') {
      const auto to = line.find(line[0] == '<' ? '>' : '"', 1);
      if (to != std::string_view::npos) out.emplace_back(line.substr(0, to + 1));
      continue;
    }
    std::size_t to = 0;
    while (to < line.size() && (std::isalnum(static_cast<unsigned char>(line[to])) != 0 || line[to] == '_')) ++to;
    if (to > 0 && std::isdigit(static_cast<unsigned char>(line[0])) == 0) out.emplace_back(line.substr(0, to));
  }
  return out;
}

}  // namespace kk::analysis
