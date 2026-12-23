#pragma once
// Whether a JSON value fits a JSON schema: as much of it as the answers of the agents are held to (docs/adr/0097).
#include <algorithm>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <regex>
#include <string>

namespace kk::test {

// "" when it fits, else the first place where it does not: "gives[0].claim is not one of the forms".
inline std::string misfit(const nlohmann::json& schema, const nlohmann::json& value, const std::string& at = "answer") {
  const auto type = schema.value("type", "");
  if (type == "object" ? !value.is_object() : type == "array" ? !value.is_array() : type == "string" ? !value.is_string() : type == "boolean" ? !value.is_boolean() : !type.empty()) {
    return at + " is no " + type;
  }
  if (schema.contains("enum") && std::ranges::find(schema["enum"], value) == schema["enum"].end()) return at + " is " + value.dump() + ", none of " + schema["enum"].dump();
  if (schema.contains("pattern") && !std::regex_search(value.get<std::string>(), std::regex(schema["pattern"].get<std::string>()))) return at + " is " + value.dump() + ", not of the form";
  if (value.is_array()) {
    if (value.size() < schema.value("minItems", std::size_t{0})) return at + " is too short";
    for (std::size_t i = 0; schema.contains("items") && i < value.size(); ++i) {
      if (auto e = misfit(schema["items"], value[i], at + "[" + std::to_string(i) + "]"); !e.empty()) return e;
    }
  }
  if (!value.is_object()) return {};
  for (const auto& name : schema.value("required", nlohmann::json::array())) {
    if (!value.contains(name.get<std::string>())) return at + " lacks " + name.get<std::string>();
  }
  const auto known = schema.value("properties", nlohmann::json::object());
  for (const auto& [name, x] : value.items()) {
    if (!known.contains(name)) {
      if (schema.value("additionalProperties", true)) continue;
      return at + " has a field " + name;
    }
    if (auto e = misfit(known[name], x, at + "." + name); !e.empty()) return e;
  }
  return {};
}

}  // namespace kk::test
