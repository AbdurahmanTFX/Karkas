#include "kk/analysis/signature.hpp"

#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <string>
#include <string_view>

#include "kk/base/text.hpp"

namespace kk::analysis {

using json = nlohmann::json;

Signature decode_signature(std::string_view json_text) {
  Signature s;
  try {
    auto j = json::parse(json_text);
    s.ret = j.value("ret", "");
    s.is_const = j.value("const", false);
    s.is_noexcept = j.value("noexcept", false);
    for (const auto& p : j.value("params", json::array())) s.params.emplace_back(p.at(0).get<std::string>(), p.at(1).get<std::string>());
  } catch (const json::exception&) {
  }
  return s;
}

std::string card_type(std::string t) {
  if (auto eq = t.find('='); eq != std::string::npos) t = t.substr(0, eq);
  for (const char* w : {"const", "volatile", "static", "inline", "virtual", "explicit", "constexpr", "typename", "struct",
                        "class", "enum", "extern", "mutable", "friend"}) {
    t = std::regex_replace(t, std::regex(std::string("\\b") + w + "\\b"), "");
  }
  t = base::replace_all(t, "&", "");
  t = base::replace_all(t, "\"", "");
  t = base::replace_all(t, "#", "");
  t = std::regex_replace(t, std::regex("\\s+"), " ");
  t = std::regex_replace(t, std::regex(" ?\\* ?"), "*");
  t = std::regex_replace(t, std::regex(" ?([<>,]) ?"), "$1");
  return std::string(base::trim(t));
}

const std::set<std::string>& common_call_names() {
  static const std::set<std::string> names = {
      "size", "push_back", "emplace_back", "begin", "end", "get", "set", "run", "process", "open", "close", "read",
      "write", "start", "stop", "init", "reset", "clear", "data", "value", "push", "pop", "find", "insert", "erase",
      "empty", "front", "back", "load", "store", "count", "make", "create", "update", "apply", "main", "CHECK",
      "REQUIRE", "log", "error", "ok", "has_value", "fill", "capacity", "min", "max", "abs", "move", "swap",
      "is_null", "str", "text", "name", "path", "type", "id", "parse", "dump", "load", "save", "list", "add",
      "release", "request_stop", "stop_requested",
      // logging levels (spdlog::debug, logger.info ...): never a call of a block (ADR 0029)
      "trace", "debug", "info", "warn", "warning", "critical"};
  return names;
}

}  // namespace kk::analysis
