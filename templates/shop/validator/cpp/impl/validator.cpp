#include "validator.hpp"

#include <algorithm>
#include <charconv>
#include <locale>
#include <sstream>
#include <system_error>

namespace validator {

namespace {

std::optional<double> whole_in(const std::string& text) {
  long long value = 0;
  const auto end = text.data() + text.size();
  const auto [stop, error] = std::from_chars(text.data(), end, value);
  if (error != std::errc() || stop != end) return std::nullopt;
  return static_cast<double>(value);
}

std::optional<double> number_in(const std::string& text) {
  std::istringstream in(text);
  in.imbue(std::locale::classic());  // a point, whatever the system writes
  double value = 0;
  if (!(in >> std::noskipws >> value) || in.peek() != std::istringstream::traits_type::eof()) return std::nullopt;
  return value;
}

double letters(const std::string& utf8) {
  return static_cast<double>(std::count_if(utf8.begin(), utf8.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0u) != 0x80u; }));
}

std::string wrong(const Field& f, const std::string& text) {
  std::optional<double> size;
  switch (f.kind) {
    case Field::Kind::Text: size = letters(text); break;
    case Field::Kind::Whole: size = whole_in(text); break;
    case Field::Kind::Number: size = number_in(text); break;
    case Field::Kind::YesNo:
      if (text == "true" || text == "false") size = f.least.value_or(0);
      break;
  }
  if (!size) return "kind";
  if (f.least && *size < *f.least) return "small";
  if (f.most && *size > *f.most) return "large";
  return f.test && !f.test(text) ? "form" : "";
}

}  // namespace

Validator::Validator(std::vector<Field> fields) : fields_(std::move(fields)) {}

std::vector<Problem> Validator::check(const Record& record) const {
  std::vector<Problem> out;
  for (const auto& f : fields_) {
    const auto it = record.find(f.name);
    if (it == record.end()) {
      if (f.required) out.push_back({f.name, "missing"});
    } else if (const auto code = wrong(f, it->second); !code.empty()) {
      out.push_back({f.name, code});
    }
  }
  for (const auto& [name, value] : record) {
    if (std::none_of(fields_.begin(), fields_.end(), [&](const Field& f) { return f.name == name; })) out.push_back({name, "unknown"});
  }
  return out;
}

}  // namespace validator
