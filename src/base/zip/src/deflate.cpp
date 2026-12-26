#include "deflate.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <vector>

namespace kk::base {

namespace {

constexpr std::size_t kFarthest = 32768, kLongest = 258, kShortest = 3;

struct Token {
  std::uint16_t length = 0;    // 0: the byte in `distance`
  std::uint16_t distance = 0;  // less one: 32768 fits
};

struct Range {
  unsigned symbol = 0;
  int extra = 0;
  unsigned base = 0;
};

// The symbols 257..285 of the lengths 3..258: four to each number of extra bits, the first eight have none.
Range length_range(unsigned length) {
  if (length == kLongest) return {285, 0, 258};
  const unsigned x = length - 3;
  if (x < 8) return {257 + x, 0, length};
  const int extra = std::bit_width(x) - 3;
  const unsigned quarter = x >> extra;  // 4..7
  return {257 + 4 * static_cast<unsigned>(extra) + quarter, extra, (quarter << extra) + 3};
}

// The symbols 0..29 of the distances 1..32768: two to each number of extra bits, the first four have none.
Range distance_range(unsigned distance) {
  const unsigned x = distance - 1;
  if (x < 4) return {x, 0, distance};
  const int extra = std::bit_width(x) - 2;
  const unsigned half = x >> extra;  // 2..3
  return {2 * static_cast<unsigned>(extra) + half, extra, (half << extra) + 1};
}

int cost(unsigned symbol) { return symbol < 144 ? 8 : symbol < 256 ? 9 : symbol < 280 ? 7 : 8; }

std::vector<Token> tokens_of(std::string_view in) {
  constexpr std::size_t kSlots = 1U << 15;
  constexpr int kTries = 48;
  constexpr std::size_t kNone = ~std::size_t{0};
  std::vector<std::size_t> head(kSlots, kNone), before(in.size(), kNone);
  const auto at = [&](std::size_t i) { return static_cast<unsigned char>(in[i]); };
  const auto slot = [&](std::size_t i) { return ((at(i) | at(i + 1) << 8 | static_cast<std::uint32_t>(at(i + 2)) << 16) * 2654435761U) >> 17; };
  const auto enter = [&](std::size_t i) {
    if (i + kShortest > in.size()) return;
    auto& h = head[slot(i)];
    before[i] = h;
    h = i;
  };
  std::vector<Token> out;
  out.reserve(in.size() / 3);
  for (std::size_t i = 0; i < in.size();) {
    std::size_t best = 0, from = 0;
    if (i + kShortest <= in.size()) {
      const auto room = std::min(kLongest, in.size() - i);
      int tries = kTries;
      for (auto j = head[slot(i)]; j != kNone && i - j <= kFarthest && tries-- > 0; j = before[j]) {
        if (best > 0 && in[j + best] != in[i + best]) continue;
        std::size_t n = 0;
        while (n < room && in[j + n] == in[i + n]) ++n;
        if (n > best) best = n, from = j;
        if (best == room) break;
      }
    }
    if (best < kShortest) best = 1, out.push_back({0, at(i)});
    else out.push_back({static_cast<std::uint16_t>(best), static_cast<std::uint16_t>(i - from - 1)});
    for (std::size_t k = 0; k < best; ++k) enter(i + k);
    i += best;
  }
  return out;
}

}  // namespace

void Deflate::bits(std::uint32_t value, int count) {
  held_ |= static_cast<std::uint64_t>(value) << count_;
  for (count_ += count; count_ >= 8; count_ -= 8, held_ >>= 8) out_.push_back(static_cast<char>(held_ & 0xFF));
}

void Deflate::code(std::uint32_t value, int count) {
  std::uint32_t turned = 0;
  for (int i = 0; i < count; ++i) turned |= (value >> i & 1U) << (count - 1 - i);
  bits(turned, count);
}

void Deflate::literal(unsigned s) {
  if (s < 144) code(0x30 + s, 8);
  else if (s < 256) code(0x190 + s - 144, 9);
  else if (s < 280) code(s - 256, 7);
  else code(0xC0 + s - 280, 8);
}

void Deflate::align() {
  if (count_ > 0) bits(0, 8 - count_);
}

void Deflate::stored(std::string_view piece) {
  for (constexpr std::size_t kMost = 65535; !piece.empty(); piece.remove_prefix(std::min(kMost, piece.size()))) {
    const auto n = static_cast<std::uint32_t>(std::min(kMost, piece.size()));
    bits(0, 3);  // not the last one, as it is
    align();
    bits(n, 16);
    bits(~n & 0xFFFF, 16);
    out_.append(piece.substr(0, n));
  }
}

void Deflate::add(std::string_view piece) {
  const auto tokens = tokens_of(piece);
  std::size_t packed = 3 + 7;
  for (const auto& t : tokens) {
    if (t.length == 0) {
      packed += static_cast<std::size_t>(cost(t.distance));
      continue;
    }
    const auto l = length_range(t.length), d = distance_range(t.distance + 1U);
    packed += static_cast<std::size_t>(cost(l.symbol) + l.extra + 5 + d.extra);
  }
  if (packed >= piece.size() * 8) {
    stored(piece);
    return;
  }
  bits(0, 1);  // not the last one
  bits(1, 2);  // the fixed codes
  for (const auto& t : tokens) {
    if (t.length == 0) {
      literal(t.distance);
      continue;
    }
    const auto l = length_range(t.length), d = distance_range(t.distance + 1U);
    literal(l.symbol);
    bits(t.length - l.base, l.extra);
    code(d.symbol, 5);
    bits(t.distance + 1U - d.base, d.extra);
  }
  literal(256);
}

void Deflate::finish() {
  bits(1, 1);  // the last one, empty
  bits(1, 2);
  literal(256);
  align();
}

std::uint32_t crc32(std::uint32_t so_far, std::string_view piece) {
  static const auto kTable = [] {
    std::array<std::uint32_t, 256> t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
      std::uint32_t c = i;
      for (int k = 0; k < 8; ++k) c = (c & 1U) != 0 ? 0xEDB88320U ^ (c >> 1) : c >> 1;
      t[i] = c;
    }
    return t;
  }();
  std::uint32_t c = ~so_far;
  for (const char ch : piece) c = kTable[(c ^ static_cast<unsigned char>(ch)) & 0xFF] ^ (c >> 8);
  return ~c;
}

}  // namespace kk::base
