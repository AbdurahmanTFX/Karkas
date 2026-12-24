#pragma once
// Reading a field of JSON that others wrote (a model, a client, a file), and writing JSON of any text.
#include <nlohmann/json_fwd.hpp>
#include <string>

namespace kk::base {

// The text of field `key`: "" when `j` is no object, has no such field or it is no string.
std::string json_str(const nlohmann::json& j, const char* key);
// The same for a field a model may give in another type: a number or an object as its JSON; "" for null.
std::string json_text(const nlohmann::json& j, const char* key);
// JSON text; bytes that are no UTF-8 are replaced, where the library would throw.
std::string dump_json(const nlohmann::json& j, int indent = -1);

}  // namespace kk::base
