#include "chats.hpp"

#include <algorithm>
#include <array>
#include <ctime>
#include <fstream>
#include <nlohmann/json.hpp>
#include <regex>
#include <system_error>
#include <vector>

#include "kk/base/hash.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/snapshot.hpp"

namespace kk::build {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr std::int64_t kForgotten = 14 * 24 * 60 * 60;  // seconds: a chat nobody wrote in for so long

std::int64_t number(const json& j, const char* key) { return j.contains(key) && j[key].is_number() ? j[key].get<std::int64_t>() : 0; }

// The name of a chat comes from outside: its hash is the name of the file.
fs::path chat_file(const fs::path& root, const std::string& id) { return edit::snapshot_folder(root) / ("chat-" + base::xxh3_hex(id) + ".json"); }

std::optional<Chat> read_chat(const fs::path& file) {
  const auto text = base::read_file(file);
  const auto j = text ? json::parse(*text, nullptr, false) : json();
  if (!j.is_object()) return std::nullopt;
  return Chat{base::json_str(j, "since"), number(j, "at"), base::json_str(j, "began"), number(j, "began_at"), static_cast<int>(number(j, "held")), base::json_str(j, "transcript")};
}

// "2026-12-31T10:00:00", as the lines of a transcript begin their time.
std::string as_written(std::int64_t at) {
  const auto t = static_cast<std::time_t>(at);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &t);
#else
  gmtime_r(&t, &tm);
#endif
  char text[32];
  return std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%S", &tm) > 0 ? text : "";
}

void add(Acts& out, const std::string& tool, const json& input, const fs::path& root) {
  static constexpr std::array<std::string_view, 4> kWrites = {"Edit", "Write", "MultiEdit", "NotebookEdit"};
  static constexpr std::array<std::string_view, 13> kLooks = {"Read", "Grep", "Glob", "LS", "LSP", "WebFetch", "WebSearch", "TodoWrite", "AskUserQuestion", "Skill", "ToolSearch", "ExitPlanMode", "BashOutput"};
  static constexpr std::array<std::string_view, 3> kChanges = {"kk_propose_change", "kk_shop", "kk_cut"};  // of the tools of Karkas
  if (std::ranges::contains(kWrites, tool)) {
    const auto file = fs::path(base::json_str(input, tool == "NotebookEdit" ? "notebook_path" : "file_path"));
    if (!file.empty()) out.files.insert(base::rel_str(root, base::normalize(file.is_absolute() ? file : root / file)));
  } else if (const auto own = tool.rfind("__kk_"); own != std::string::npos) {
    const auto name = tool.substr(own + 2);
    if (name == "kk_done" && !base::trim(base::json_str(input, "ask")).empty()) out.asks = true;
    out.may = out.may || std::ranges::contains(kChanges, name);
  } else if (tool == "Bash" || tool == "PowerShell") {
    out.may = out.may || !only_looks(base::json_str(input, "command"));
  } else if (!std::ranges::contains(kLooks, tool)) {
    out.may = true;
  }
}

}  // namespace

std::optional<Chat> load_chat(const fs::path& root, const std::string& id) { return read_chat(chat_file(root, id)); }

void save_chat(const fs::path& root, const std::string& id, const Chat& c) {
  const json j = {{"since", c.since}, {"at", c.at}, {"began", c.began}, {"began_at", c.began_at}, {"held", c.held}, {"transcript", c.transcript}};
  (void)base::write_file(chat_file(root, id), j.dump(-1, ' ', false, json::error_handler_t::replace) + "\n");
}

std::map<std::string, Chat> other_chats(const fs::path& root, const std::string& except) {
  std::map<std::string, Chat> out;
  std::vector<fs::path> gone;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(edit::snapshot_folder(root), ec)) {
    const auto name = e.path().filename().string();
    if (!name.starts_with("chat-") || !name.ends_with(".json")) continue;
    auto c = read_chat(e.path());
    if (!c || base::unix_now() - c->at > kForgotten) gone.push_back(e.path());
    else if (except.empty() || e.path() != chat_file(root, except)) out.emplace(name, std::move(*c));
  }
  for (const auto& f : gone) fs::remove(f, ec);
  return out;
}

Acts acts_of(const std::string& transcript, const fs::path& root, std::int64_t since) {
  Acts out;
  std::ifstream in(transcript, std::ios::binary);
  if (transcript.empty() || !in) return out;
  out.known = true;
  const auto from = as_written(since);
  for (std::string line; std::getline(in, line);) {
    if (!base::contains(line, "\"tool_use\"")) continue;
    const auto j = json::parse(line, nullptr, false);
    if (!j.is_object() || base::json_str(j, "timestamp").substr(0, from.size()) < from) continue;
    if (!j.contains("message") || !j["message"].is_object() || !j["message"].contains("content") || !j["message"]["content"].is_array()) continue;
    for (const auto& b : j["message"]["content"]) {
      if (b.is_object() && base::json_str(b, "type") == "tool_use") add(out, base::json_str(b, "name"), b.contains("input") && b["input"].is_object() ? b["input"] : json::object(), root);
    }
  }
  return out;
}

bool only_looks(std::string_view command) {
  static const std::regex nowhere(R"((\d|&)?>+\s*(/dev/null|&\d))");
  static const std::regex ends(R"(\|\||&&|[|;&\n])");
  static constexpr std::array<std::string_view, 27> kLooks = {"cat",  "cd",   "cmp",  "cut",  "diff", "du",   "echo", "egrep", "false",  "fgrep", "file", "grep",  "head", "ls",
                                                               "jq",   "nl",   "pwd",  "rg",   "sort", "stat", "tail", "true",  "tr",     "tree",  "uniq", "wc",    "which"};
  static constexpr std::array<std::string_view, 8> kOfGit = {"blame", "branch", "diff", "log", "ls-files", "show", "status", "grep"};
  const auto text = std::regex_replace(std::string(command), nowhere, "");
  if (text.find_first_of(">`") != std::string::npos || base::contains(text, "$(")) return false;
  bool any = false;
  for (std::sregex_token_iterator it(text.begin(), text.end(), ends, -1), end; it != end; ++it) {
    const auto words = base::split_ws(it->str());
    if (words.empty()) continue;
    any = true;
    if (std::ranges::contains(kLooks, words.front())) continue;
    if (words.front() == "git" && words.size() > 1 && std::ranges::contains(kOfGit, words[1])) continue;
    if (words.front() == "sed" && words.size() > 1 && words[1] == "-n") continue;
    if (words.front() == "find" && std::ranges::none_of(words, [](const std::string& w) { return w.starts_with("-exec") || w == "-delete" || w.starts_with("-ok") || w.starts_with("-fprint"); })) continue;
    return false;
  }
  return any;
}

}  // namespace kk::build
