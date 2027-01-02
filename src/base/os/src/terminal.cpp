#include "kk/base/terminal.hpp"

#include <array>
#include <cctype>
#include <string_view>

#include "kk/base/text.hpp"

namespace kk::base {

namespace {

// A terminal and what stands between it and the program.
struct Terminal {
  std::string_view name, args;
};
constexpr std::array kTerminals = {
    Terminal{"kitty", ""},           Terminal{"foot", ""},     Terminal{"alacritty", "-e"},   Terminal{"ghostty", "-e"},
    Terminal{"wezterm", "start --"}, Terminal{"konsole", "-e"}, Terminal{"gnome-terminal", "--"}, Terminal{"kgx", "--"},
    Terminal{"xfce4-terminal", "-x"}, Terminal{"xdg-terminal-exec", ""}, Terminal{"xterm", "-e"},
};

std::string name_of(std::string_view program) {
  if (const auto cut = program.find_last_of("/\\"); cut != std::string_view::npos) program.remove_prefix(cut + 1);
  return to_lower(program);
}

std::vector<std::string> with_args(const std::string& program, std::string_view args) {
  std::vector<std::string> out = {program};
  for (auto& w : split_ws(args)) out.push_back(std::move(w));
  return out;
}

// For cmd.exe, which reads the line itself: no character that ends a word, names a variable or starts another command.
std::string plain(std::string_view text) {
  std::string out;
  for (const char c : text) out += c == '"' ? '\'' : std::string_view("%\n\r\t").contains(c) ? ' ' : c;
  for (const std::string_view bad : {"&", "|", "<", ">", "^", "!"}) out = replace_all(out, bad, "");
  return out;
}

std::string quoted(const std::string& word) {
  bool simple = !word.empty();
  for (const char c : word) simple = simple && (std::isalnum(static_cast<unsigned char>(c)) != 0 || std::string_view("/._-+=:,@").contains(c));
  return simple ? word : "'" + replace_all(word, "'", "'\\''") + "'";
}

}  // namespace

std::vector<std::string> terminal_program(const EditorLookup& l) {
  if (const auto own = l.env("TERMINAL"); !own.empty() && !l.find(own).empty()) {
    for (const auto& t : kTerminals) {
      if (t.name == name_of(own)) return with_args(own, t.args);
    }
    return {own, "-e"};
  }
  for (const auto& t : kTerminals) {
    if (!l.find(std::string(t.name)).empty()) return with_args(std::string(t.name), t.args);
  }
  return {};
}

const std::vector<std::string>& ai_session_variables() {
  static const std::vector<std::string> kNames = {"CLAUDECODE", "CLAUDE_CODE_ENTRYPOINT", "CLAUDE_CODE_SESSION_ID", "CLAUDE_CODE_CHILD_SESSION", "CLAUDE_CODE_SSE_PORT",
                                                  "CLAUDE_CODE_MESSAGING_SOCKET", "CLAUDE_CODE_MESSAGING_TOKEN", "CLAUDE_CODE_BRIDGE_SESSION_ID", "CLAUDE_CODE_SESSION_ATTENDED",
                                                  "CLAUDE_CODE_CHILD_NOTES_DIR"};
  return kNames;
}

std::vector<std::string> in_terminal(const std::vector<std::string>& argv, const std::filesystem::path& folder, const EditorLookup& l) {
  if (argv.empty() || argv.front().empty()) return {};
  if (l.windows) {
    std::string line = "start \"\" /D \"" + plain(folder.string()) + "\"";
    for (const auto& a : argv) line += " \"" + plain(a) + "\"";
    return {"cmd.exe", "/d", "/s", "/c", line};
  }
  auto out = terminal_program(l);
  if (out.empty()) return {};
  // A program of npm finds its node beside itself. What the user set stays.
  std::string unset = "unset";
  for (const auto& v : ai_session_variables()) unset += " " + v;
  out.insert(out.end(), {"/bin/sh", "-c",
                         unset + "; case \"$1\" in */*) PATH=\"${1%/*}:$PATH\";; esac; cd \"$0\" && \"$@\"; exec \"${SHELL:-/bin/sh}\"",
                         folder.string()});
  out.insert(out.end(), argv.begin(), argv.end());
  return out;
}

std::string typed_command(const std::vector<std::string>& argv, const std::filesystem::path& folder) {
  std::string out = "cd " + quoted(folder.string()) + " &&";
  for (std::size_t i = 0; i < argv.size(); ++i) out += " " + quoted(i == 0 ? std::filesystem::path(argv[i]).filename().string() : argv[i]);
  return out;
}

}  // namespace kk::base
