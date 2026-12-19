#include "kk/agents/session_report.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <iterator>
#include <nlohmann/json.hpp>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/core/json_text.hpp"
#include "kk/core/text.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

std::int64_t count_of(const json& o, const char* k) { return o.is_object() && o.contains(k) && o[k].is_number() ? o[k].get<std::int64_t>() : std::int64_t{0}; }

const json& part_of(const json& o, const char* k) {
  static const json kNone = json::object();
  return o.is_object() && o.contains(k) && o[k].is_object() ? o[k] : kNone;
}

// {"error": "words"} or {"error": {"message": "words"}}
std::string error_of(const json& o) {
  auto words = core::json_str(o, "error");
  return words.empty() ? core::json_str(part_of(o, "error"), "message") : words;
}

// What a client reports of one session, in the words of Claude Code's result line: the input without what the cache gave
// or took, the output with the thinking in it.
struct Reported {
  bool failed = false;
  std::string words, model;
  std::int64_t input = 0, output = 0, cache_read = 0, cache_write = 0, ms = 0, turns = 0;
  double usd = 0;

  [[nodiscard]] std::string line() const {
    json j = {{"type", "result"},
              {"is_error", failed},
              {"result", words},
              {"duration_ms", ms},
              {"num_turns", turns},
              {"usage",
               {{"input_tokens", std::max<std::int64_t>(input, 0)},
                {"output_tokens", output},
                {"cache_read_input_tokens", cache_read},
                {"cache_creation_input_tokens", cache_write}}}};
    if (!model.empty()) j["model"] = model;
    if (usd > 0) j["total_cost_usd"] = usd;
    return core::dump_json(j);
  }
};

// Antigravity, `agy -p --output-format json`: one line at the end.
std::optional<Reported> agy_report(const json& j) {
  if (!j.contains("conversation_id") || core::json_str(j, "status").empty() || !j.contains("usage")) return std::nullopt;
  const auto& u = part_of(j, "usage");
  Reported r;
  r.failed = core::json_str(j, "status") != "SUCCESS";
  r.words = r.failed ? error_of(j) : std::string();
  if (r.words.empty()) r.words = core::json_str(j, "response");
  if (j.contains("duration_seconds") && j["duration_seconds"].is_number()) r.ms = static_cast<std::int64_t>(j["duration_seconds"].get<double>() * 1000.0 + 0.5);
  r.turns = count_of(j, "num_turns");
  r.input = count_of(u, "input_tokens");  // the cache reads are counted apart
  r.output = count_of(u, "output_tokens");
  r.cache_read = count_of(u, "cache_read_tokens");
  return r;
}

// Gemini CLI, `--output-format stream-json`: its last line, {"type":"result","status":...,"stats":{...}}. Its input has the
// cache in it, its output not the thinking; the total has everything.
std::optional<Reported> gemini_report(const json& j) {
  if (core::json_str(j, "type") != "result" || !j.contains("stats") || j.contains("usage")) return std::nullopt;
  const auto& st = part_of(j, "stats");
  Reported r;
  r.failed = core::json_str(j, "status") == "error";
  r.words = error_of(j);
  r.ms = count_of(st, "duration_ms");
  const auto shown = count_of(st, "input_tokens");
  r.cache_read = count_of(st, "cached");
  r.input = shown - r.cache_read;
  r.output = std::max(count_of(st, "output_tokens"), count_of(st, "total_tokens") - shown);
  std::int64_t most = -1;  // it may ask a small model on the side: the one that did the work names the price
  for (const auto& [name, m] : part_of(st, "models").items()) {
    if (const auto n = count_of(m, "total_tokens"); n > most) {
      most = n;
      r.model = name;
    }
  }
  return r;
}

// Qwen Code, `--output-format stream-json`: Claude Code's result line, but the input has the cache in it and the words of an
// error lie in "error". Claude Code's own line has no total of tokens.
std::optional<Reported> qwen_report(const json& j) {
  const auto& u = part_of(j, "usage");
  const bool own_error = j.contains("error") && !j.contains("result");
  if (core::json_str(j, "type") != "result" || j.contains("total_cost_usd") || (!u.contains("total_tokens") && !own_error)) return std::nullopt;
  Reported r;
  r.failed = j.contains("is_error") && j["is_error"] == true;
  r.words = r.failed ? error_of(j) : core::json_str(j, "result");
  r.ms = count_of(j, "duration_ms");
  r.turns = count_of(j, "num_turns");
  const auto shown = count_of(u, "input_tokens");
  r.cache_read = count_of(u, "cache_read_input_tokens");
  r.input = shown - r.cache_read;
  r.output = std::max(count_of(u, "output_tokens"), count_of(u, "total_tokens") - shown);
  return r;
}

// Clients without a line at the end: Codex (`exec --json`: usage with every turn.completed, the cache inside the input) and
// OpenCode (`run --format json`: tokens and cost with every step_finish, the thinking apart).
std::optional<Reported> events_report(const std::vector<std::string>& lines) {
  Reported r;
  bool any = false;
  for (const auto& line : lines) {
    if (!line.starts_with('{')) continue;
    const auto j = json::parse(line, nullptr, false);
    if (!j.is_object()) continue;
    const auto type = core::json_str(j, "type");
    const auto& part = part_of(j, "part");
    if (type == "turn.completed") {
      const auto& u = part_of(j, "usage");
      const auto read = count_of(u, "cached_input_tokens"), wrote = count_of(u, "cache_write_input_tokens");
      r.input += count_of(u, "input_tokens") - read - wrote;
      r.output += count_of(u, "output_tokens");
      r.cache_read += read;
      r.cache_write += wrote;
      ++r.turns;
      r.failed = false;
      any = true;
    } else if (type == "step_finish" && part.contains("tokens")) {
      const auto& t = part_of(part, "tokens");
      r.input += count_of(t, "input");
      r.output += count_of(t, "output") + count_of(t, "reasoning");
      r.cache_read += count_of(part_of(t, "cache"), "read");
      r.cache_write += count_of(part_of(t, "cache"), "write");
      if (part.contains("cost") && part["cost"].is_number()) r.usd += part["cost"].get<double>();
      ++r.turns;
      any = true;
    } else if (type == "turn.failed" || (type == "error" && !error_of(j).empty())) {
      r.failed = true;
      r.words = error_of(j);
      any = true;
    } else if (type == "item.completed" && core::json_str(part_of(j, "item"), "type") == "agent_message") {
      r.words = core::json_str(part_of(j, "item"), "text");
    } else if (type == "text" && !core::json_str(part, "text").empty()) {
      r.words = core::json_str(part, "text");
    }
  }
  return any ? std::optional<Reported>(std::move(r)) : std::nullopt;
}

}  // namespace

std::string session_result(const std::string& output) {
  const auto lines = core::split(output, '\n');
  for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
    const bool result = it->find("\"type\":\"result\"") != std::string::npos;
    if (!result && (!it->starts_with('{') || it->find("\"conversation_id\"") == std::string::npos)) continue;
    const auto j = json::parse(*it, nullptr, false);
    if (!j.is_object()) {
      if (result) return *it;
      continue;
    }
    for (const auto& report : {agy_report(j), gemini_report(j), qwen_report(j)}) {
      if (report) return report->line();
    }
    if (result) return *it;
  }
  const auto events = events_report(lines);
  return events ? events->line() : std::string();
}

std::string answer_of(const std::string& result_line) {
  auto j = json::parse(result_line, nullptr, false);
  if (!j.is_object() || !j.contains("result") || !j["result"].is_string()) return {};
  const auto text = j["result"].get<std::string>();
  if (!j.contains("is_error") || j["is_error"] != true) return error_line(text);
  for (const auto& l : core::split(text, '\n')) {
    if (auto first = error_line(l); !first.empty()) return first;
  }
  return {};
}

std::string error_line(std::string_view text) {
  std::string last;
  for (const auto& line : core::split(text, '\n')) {
    std::string clean;
    for (std::size_t i = 0; i < line.size(); ++i) {
      if (line[i] == '\x1b') {  // a terminal's escape: CSI (ESC [ ... final byte), OSC (ESC ] ... BEL), or ESC + one
        if (i + 1 < line.size() && line[i + 1] == '[') {
          for (i += 2; i < line.size() && (line[i] < '@' || line[i] > '~'); ++i) {
          }
        } else if (i + 1 < line.size() && line[i + 1] == ']') {
          for (i += 2; i < line.size() && line[i] != '\a'; ++i) {
          }
        } else {
          ++i;
        }
        continue;
      }
      if (line[i] != '\r') clean.push_back(line[i]);
    }
    if (auto t = core::trim(clean); !t.empty()) last = std::string(t);
  }
  if (last.size() > 200) {
    std::size_t n = 197;
    while (n > 0 && (static_cast<unsigned char>(last[n]) & 0xC0) == 0x80) --n;  // not inside a UTF-8 character
    last = last.substr(0, n) + "...";
  }
  return last;
}

std::string short_error(std::string_view error_line) {
  constexpr std::string_view kShort = "\"short_error\":\"";
  if (auto at = error_line.find(kShort); at != std::string_view::npos) {
    std::string out;
    for (std::size_t i = at + kShort.size(); i < error_line.size() && error_line[i] != '"'; ++i) {
      if (error_line[i] == '\\' && i + 1 < error_line.size()) ++i;
      out += error_line[i];
    }
    if (!out.empty()) return out;
  }
  return std::string(error_line);
}

std::string usage_limit(const std::string& result_line) {
  auto j = json::parse(result_line, nullptr, false);
  if (!j.is_object()) return {};
  auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
  bool error = j.contains("is_error") && j["is_error"].is_boolean() && j["is_error"].get<bool>();
  int status = j.contains("api_error_status") && j["api_error_status"].is_number_integer() ? j["api_error_status"].get<int>() : 0;
  auto text = str("result");
  if (!error) return {};
  if (str("api_error") == "usage_limit_reached" || text.starts_with("You've hit your") ||
      (status == 429 && text.find("limit") != std::string::npos)) {
    return text.empty() ? str("api_error") : text;
  }
  return {};
}

std::string refusal(const std::string& result_line) {
  auto j = json::parse(result_line, nullptr, false);
  if (!j.is_object()) return {};
  auto str = [&](const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); };
  auto text = str("result");
  if (str("stop_reason") == "refusal" || text.find("safeguards flagged") != std::string::npos) {
    return text.empty() ? "refusal" : text;
  }
  return {};
}

std::string connection_failed(const std::string& result_line) {
  auto j = json::parse(result_line, nullptr, false);
  if (!j.is_object() || !j.contains("is_error") || j["is_error"] != true) return {};
  const bool said = j.contains("api_error") && j["api_error"] == "connection_failed";
  const auto text = answer_of(result_line);
  return said ? (text.empty() ? std::string("connection_failed") : text) : network_lost(text);
}

std::string network_lost(std::string_view text) {
  static constexpr std::string_view kSigns[] = {"no such host",         "network issue",     "network error",        "network is unreachable",
                                                "connection refused",   "connection reset",  "no route to host",     "could not resolve",
                                                "i/o timeout",          "dial tcp",          "enotfound",            "econnrefused",
                                                "econnreset",           "etimedout",         "eai_again",            "getaddrinfo",
                                                "can't reach the api server"};
  for (const auto& line : core::split(text, '\n')) {
    const std::string low = core::to_lower(line);
    if (std::any_of(std::begin(kSigns), std::end(kSigns), [&](std::string_view sign) { return low.find(sign) != std::string::npos; })) {
      return short_error(error_line(line));
    }
  }
  return {};
}

std::string quota_reached(std::string_view error_line) {
  const std::string low = core::to_lower(std::string(error_line));
  static constexpr std::string_view kSigns[] = {"resource_exhausted", "quota",      "rate limit", "rate_limit", "ratelimit",
                                                "too many requests",  "code 429",   "status 429", "error 429",  "usage limit"};
  if (std::none_of(std::begin(kSigns), std::end(kSigns), [&](std::string_view sign) { return low.find(sign) != std::string::npos; })) {
    return {};
  }
  return short_error(error_line);
}

std::int64_t quota_reset_s(std::string_view text) {
  static const std::regex said(R"((?:resets?|retry|try again)\s+(?:in|after)\s+((?:\d+(?:\.\d+)?\s*[a-z]+[\s,]*)+))", std::regex::icase);
  static const std::regex part(R"((\d+(?:\.\d+)?)\s*([a-z]+))", std::regex::icase);
  std::match_results<std::string_view::const_iterator> m;
  if (!std::regex_search(text.begin(), text.end(), m, said)) return 0;
  const std::string span = m[1].str();
  double total = 0;
  for (auto it = std::sregex_iterator(span.begin(), span.end(), part); it != std::sregex_iterator(); ++it) {
    const double n = std::strtod((*it)[1].str().c_str(), nullptr);
    const auto unit = core::to_lower((*it)[2].str());
    if (unit.starts_with("ms") || unit.starts_with("milli")) total += n / 1000;
    else if (unit.starts_with("d")) total += n * 86400;
    else if (unit.starts_with("h")) total += n * 3600;
    else if (unit.starts_with("m")) total += n * 60;
    else if (unit.starts_with("s")) total += n;
    else break;  // the next word of the sentence
  }
  return static_cast<std::int64_t>(std::ceil(std::min(total, 60.0 * 86400)));
}

std::int64_t clock_reset_s(std::string_view text, std::int64_t now) {
  static const std::regex said(R"(resets?\s+(?:at\s+)?(?:(jan|feb|mar|apr|may|jun|jul|aug|sep|oct|nov|dec)[a-z]*\.?\s+(\d{1,2}),?\s+(?:at\s+)?)?(\d{1,2})(?::(\d{2}))?\s*(am|pm)?(?![\w:.]))",
                               std::regex::icase);
  std::match_results<std::string_view::const_iterator> m;
  if (!std::regex_search(text.begin(), text.end(), m, said)) return 0;
  const bool minutes = m[4].matched;
  const bool half = m[5].matched;
  if (!minutes && !half) return 0;  // a bare number is no time
  int hour = std::atoi(m[3].str().c_str());
  const int minute = minutes ? std::atoi(m[4].str().c_str()) : 0;
  if (half) {
    if (hour < 1 || hour > 12) return 0;
    hour = hour % 12 + (core::to_lower(m[5].str()) == "pm" ? 12 : 0);
  }
  if (hour > 23 || minute > 59) return 0;
  const auto t = static_cast<std::time_t>(now);
  std::tm at{};
#ifdef _WIN32
  if (::localtime_s(&at, &t) != 0) return 0;
#else
  if (::localtime_r(&t, &at) == nullptr) return 0;
#endif
  at.tm_hour = hour;
  at.tm_min = minute;
  at.tm_sec = 0;
  if (m[1].matched) {
    static constexpr std::string_view kMonths = "janfebmaraprmayjunjulaugsepoctnovdec";
    at.tm_mon = static_cast<int>(kMonths.find(core::to_lower(m[1].str())) / 3);
    at.tm_mday = std::atoi(m[2].str().c_str());
    if (at.tm_mday < 1 || at.tm_mday > 31) return 0;
  }
  auto moment = [&](int days, int years) {
    auto x = at;
    x.tm_mday += days;
    x.tm_year += years;
    x.tm_isdst = -1;
    return static_cast<std::int64_t>(std::mktime(&x));
  };
  auto when = moment(0, 0);
  if (when <= now) when = m[1].matched ? moment(0, 1) : moment(1, 0);
  return when > now ? when - now : 0;
}

}  // namespace kk::agents
