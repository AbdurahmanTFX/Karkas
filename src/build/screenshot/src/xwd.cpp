#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "kk/build/look.hpp"

namespace kk::build {

namespace {

// The header of a file of xwd (X11/XWDFile.h): 25 numbers of 32 bits, the highest byte first.
enum Field { HeaderSize = 0, Version = 1, Format = 2, Width = 4, Height = 5, ByteOrder = 7, BitsPerPixel = 11, BytesPerLine = 12, RedMask = 14, GreenMask = 15, BlueMask = 16, Colors = 19, Fields = 25 };
constexpr std::uint32_t kVersion = 7, kZPixmap = 2, kLargest = 16384, kColorBytes = 12;

std::uint32_t number(std::string_view bytes, std::size_t at, bool high_first) {
  std::uint32_t v = 0;
  for (std::size_t i = 0; i < 4; ++i) v |= std::uint32_t{static_cast<unsigned char>(bytes[at + i])} << (8 * (high_first ? 3 - i : i));
  return v;
}

std::uint32_t part(std::uint32_t pixel, std::uint32_t mask) { return mask == 0 ? 0 : (pixel & mask) >> std::countr_zero(mask) & 0xff; }

}  // namespace

Result<Picture> read_xwd(std::string_view bytes) {
  if (bytes.size() < 4 * std::size_t{Fields}) return fail("look", "the picture of the screen is cut");
  std::array<std::uint32_t, Fields> h{};
  for (std::size_t i = 0; i < h.size(); ++i) h[i] = number(bytes, 4 * i, true);
  if (h[Version] != kVersion || h[Format] != kZPixmap || h[BitsPerPixel] != 32) return fail("look", "the picture of the screen is of a kind Karkas does not read");
  if (h[Width] == 0 || h[Height] == 0 || h[Width] > kLargest || h[Height] > kLargest || h[Colors] > 65536 || h[BytesPerLine] < 4 * h[Width]) {
    return fail("look", "the picture of the screen has no size");
  }
  const std::size_t from = std::size_t{h[HeaderSize]} + std::size_t{h[Colors]} * kColorBytes;
  if (bytes.size() < from + std::size_t{h[BytesPerLine]} * h[Height]) return fail("look", "the picture of the screen is cut");
  Picture out{static_cast<int>(h[Width]), static_cast<int>(h[Height]), {}};
  out.pixels.reserve(std::size_t{h[Width]} * h[Height]);
  for (std::size_t y = 0; y < h[Height]; ++y) {
    for (std::size_t x = 0; x < h[Width]; ++x) {
      const auto pixel = number(bytes, from + y * h[BytesPerLine] + 4 * x, h[ByteOrder] != 0);
      out.pixels.push_back(part(pixel, h[RedMask]) << 16 | part(pixel, h[GreenMask]) << 8 | part(pixel, h[BlueMask]));
    }
  }
  return out;
}

Seen seen_on(const Picture& p, std::optional<std::uint32_t> ground) {
  std::optional<std::uint32_t> color;
  int left = p.width, right = -1, top = p.height, bottom = -1;
  std::size_t filled = 0;
  for (std::size_t i = 0; i < p.pixels.size(); ++i) {
    if (ground && p.pixels[i] == *ground) continue;
    if (color && p.pixels[i] != *color) return Seen::Something;
    color = p.pixels[i];
    ++filled;
    const int x = static_cast<int>(i) % p.width, y = static_cast<int>(i) / p.width;
    left = std::min(left, x);
    right = std::max(right, x);
    top = std::min(top, y);
    bottom = std::max(bottom, y);
  }
  if (!color) return Seen::Nothing;
  const auto box = static_cast<std::size_t>(right - left + 1) * static_cast<std::size_t>(bottom - top + 1);
  return filled == box ? Seen::Empty : Seen::Something;
}

}  // namespace kk::build
