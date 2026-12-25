#include "colors.hpp"

#include <algorithm>

namespace colors::detail {

namespace {

constexpr std::string_view kDigits = "0123456789abcdef";

std::size_t digit(char c) { return kDigits.find(c >= 'A' && c <= 'F' ? static_cast<char>(c - 'A' + 'a') : c); }

}  // namespace

int step(double part) { return static_cast<int>(255 * (part > 0 ? std::min(part, 1.0) : 0.0) + 0.5); }

std::string text(long long r, long long g, long long b, long long a) {
  std::string out = "#";
  for (const long long part : {r, g, b, a}) {
    if (part < 0 || part > 255) throw std::invalid_argument("a part of a colour is a whole number from 0 to 255, not " + std::to_string(part));
    out += kDigits[static_cast<std::size_t>(part / 16)];
    out += kDigits[static_cast<std::size_t>(part % 16)];
  }
  if (a == 255) out.resize(7);
  return out;
}

Bytes read(std::string_view text) {
  const auto digits = text.substr(std::min<std::size_t>(1, text.size()));
  const auto size = digits.size();
  if (!text.starts_with('#') || (size != 3 && size != 4 && size != 6 && size != 8) || std::ranges::any_of(digits, [](char c) { return digit(c) > 15; })) {
    throw std::invalid_argument("'" + std::string(text) + "' is no colour: #rrggbb");
  }
  const bool small = size < 6;  // one digit stands for two
  const auto part = [&](std::size_t n) {
    const auto first = digit(digits[small ? n : 2 * n]), second = small ? first : digit(digits[2 * n + 1]);
    return static_cast<std::uint8_t>(first * 16 + second);
  };
  return {part(0), part(1), part(2), size == 4 || size == 8 ? part(3) : std::uint8_t{255}};
}

}  // namespace colors::detail
