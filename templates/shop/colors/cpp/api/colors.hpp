#pragma once
// Turns a colour from numbers of 0 to 1 into bytes and into the text #rrggbb, and back. Its types are anything with r, g, b and a, yours or
// those of a library: colors::from_text<SDL_Color>("#ff8800").
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace colors {

struct Color {
  float r = 0, g = 0, b = 0, a = 1;  // 0 to 1
  bool operator==(const Color&) const = default;
};

struct Bytes {
  std::uint8_t r = 0, g = 0, b = 0, a = 255;
  bool operator==(const Bytes&) const = default;
};

namespace detail {
int step(double part);  // the nearest of 0 to 255
std::string text(long long r, long long g, long long b, long long a);
Bytes read(std::string_view text);
}  // namespace detail

template <class To = Bytes, class From>
To to_bytes(const From& color) {
  To out{};
  out.r = static_cast<decltype(out.r)>(detail::step(color.r));
  out.g = static_cast<decltype(out.g)>(detail::step(color.g));
  out.b = static_cast<decltype(out.b)>(detail::step(color.b));
  out.a = static_cast<decltype(out.a)>(detail::step(color.a));
  return out;
}

template <class To = Color, class From>
To from_bytes(const From& bytes) {
  To out{};
  out.r = static_cast<decltype(out.r)>(bytes.r / 255.0);
  out.g = static_cast<decltype(out.g)>(bytes.g / 255.0);
  out.b = static_cast<decltype(out.b)>(bytes.b / 255.0);
  out.a = static_cast<decltype(out.a)>(bytes.a / 255.0);
  return out;
}

// "#rrggbb", with an opacity below 255 "#rrggbbaa". std::invalid_argument: a part is no byte.
template <class From>
std::string to_text(const From& bytes) {
  return detail::text(bytes.r, bytes.g, bytes.b, bytes.a);
}

// "#rrggbb", "#rrggbbaa", "#rgb" or "#rgba". std::invalid_argument: it is no colour.
template <class To = Bytes>
To from_text(std::string_view text) {
  const Bytes read = detail::read(text);
  To out{};
  out.r = static_cast<decltype(out.r)>(read.r);
  out.g = static_cast<decltype(out.g)>(read.g);
  out.b = static_cast<decltype(out.b)>(read.b);
  out.a = static_cast<decltype(out.a)>(read.a);
  return out;
}

}  // namespace colors
