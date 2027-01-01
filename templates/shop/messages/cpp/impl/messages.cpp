#include "messages.hpp"

#include <charconv>
#include <utility>

namespace messages {

std::string plural_form(const std::string& language, long long count) {
  const long long n = count < 0 ? -count : count;
  if (language == "ru" || language == "uk" || language == "be") {
    const bool teen = n % 100 >= 11 && n % 100 <= 14;
    if (n % 10 == 1 && !teen) return "one";
    return n % 10 >= 2 && n % 10 <= 4 && !teen ? "few" : "many";
  }
  return n == 1 ? "one" : "other";
}

Messages::Messages(std::string language, Texts texts, std::string fallback)
    : language_(std::move(language)), fallback_(std::move(fallback)), texts_(std::move(texts)) {}

std::string Messages::say(const std::string& key, const Values& values) const {
  const auto* found = text(language_, key, values);
  if (found == nullptr) found = text(fallback_, key, values);
  if (found == nullptr) return key;
  std::string out;
  for (std::size_t i = 0; i < found->size();) {
    const auto close = (*found)[i] == '{' ? found->find('}', i) : std::string::npos;
    const auto value = close == std::string::npos ? values.end() : values.find(found->substr(i + 1, close - i - 1));
    if (value == values.end()) {
      out += (*found)[i++];
    } else {
      out += value->second;
      i = close + 1;
    }
  }
  return out;
}

const std::string* Messages::text(const std::string& language, const std::string& key, const Values& values) const {
  const auto texts = texts_.find(language);
  if (texts == texts_.end()) return nullptr;
  if (const auto it = texts->second.find(key); it != texts->second.end()) return &it->second;
  const auto count = values.find("count");
  if (count == values.end()) return nullptr;
  long long n = 0;
  const auto* const end = count->second.data() + count->second.size();
  const bool number = std::from_chars(count->second.data(), end, n).ptr == end;  // 1.5 is no whole one
  auto it = texts->second.find(key + "." + (number ? plural_form(language, n) : "other"));
  if (it == texts->second.end()) it = texts->second.find(key + ".other");
  return it == texts->second.end() ? nullptr : &it->second;
}

}  // namespace messages
