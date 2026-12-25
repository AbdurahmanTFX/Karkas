#include "kk/analysis/signature.hpp"

#include <cctype>
#include <cstddef>
#include <nlohmann/json.hpp>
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

// One pass over the text: the drift check asks for every function of every card (docs/adr/0101).
std::string card_type(std::string t) {
  static const std::set<std::string_view> kLeftOut = {"const", "volatile", "static", "inline", "virtual", "explicit", "constexpr",
                                                      "typename", "struct", "class", "enum", "extern", "mutable", "friend"};
  const auto in_word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
  const std::string_view text = std::string_view(t).substr(0, t.find('='));
  std::string out;
  bool space = false;  // one waits to be written: not at the ends, not beside a pointer or a bracket
  bool tight = true;
  const auto put = [&](std::string_view what, bool beside) {
    if (space && !tight && !beside) out += ' ';
    out += what;
    space = false;
    tight = beside;
  };
  for (std::size_t i = 0; i < text.size();) {
    const auto from = i;
    while (i < text.size() && in_word(text[i])) ++i;
    if (const auto word = text.substr(from, i - from); !word.empty()) {
      if (!kLeftOut.contains(word)) put(word, false);
      continue;
    }
    const char c = text[i++];
    if (std::isspace(static_cast<unsigned char>(c)) != 0) space = true;
    else if (c != '&' && c != '"' && c != '#') put(text.substr(from, 1), c == '*' || c == '<' || c == '>' || c == ',');
  }
  return out;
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
