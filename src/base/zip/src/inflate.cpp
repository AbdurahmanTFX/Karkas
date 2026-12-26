#include "inflate.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace kk::base {

namespace {

constexpr std::size_t kLongestCode = 15, kLiterals = 288, kDistances = 30;

struct Broken {};  // stays in this file: inflate() answers with nothing

class Bits {
 public:
  explicit Bits(std::string_view in) : in_(in) {}
  unsigned take(int n) {
    while (count_ < n) {
      if (at_ == in_.size()) throw Broken{};
      held_ |= static_cast<std::uint32_t>(static_cast<unsigned char>(in_[at_++])) << count_;
      count_ += 8;
    }
    const auto v = held_ & ((1U << n) - 1U);
    held_ >>= n;
    count_ -= n;
    return v;
  }
  // Bytes as they are, from the next whole one on.
  std::string_view bytes(std::size_t n) {
    if (in_.size() - at_ < n) throw Broken{};
    const auto out = in_.substr(at_, n);
    at_ += n;
    return out;
  }
  void align() { held_ = 0, count_ = 0; }
  [[nodiscard]] bool at_end() const { return at_ == in_.size(); }

 private:
  std::string_view in_;
  std::size_t at_ = 0;
  std::uint32_t held_ = 0;
  int count_ = 0;  // less than 8 between two calls
};

// The codes of one alphabet by their lengths: how many there are of each, and their symbols in order.
class Codes {
 public:
  explicit Codes(std::span<const std::uint8_t> lengths) {
    for (const auto n : lengths) ++count_[n];
    count_[0] = 0;
    int left = 1;
    for (std::size_t n = 1; n <= kLongestCode; ++n) {
      left = left * 2 - count_[n];
      if (left < 0) throw Broken{};  // more codes than there can be
    }
    used_ = std::ranges::count_if(lengths, [](auto n) { return n != 0; });
    if (left > 0 && used_ > 1) throw Broken{};  // one alone may stand there half
    std::array<std::uint16_t, kLongestCode + 2> from{};
    for (std::size_t n = 1; n <= kLongestCode; ++n) from[n + 1] = static_cast<std::uint16_t>(from[n] + count_[n]);
    for (std::size_t s = 0; s < lengths.size(); ++s) {
      if (lengths[s] != 0) symbols_[from[lengths[s]]++] = static_cast<std::uint16_t>(s);
    }
  }
  unsigned next(Bits& in) const {
    int code = 0, first = 0, index = 0;
    for (std::size_t n = 1; n <= kLongestCode; ++n) {
      code |= static_cast<int>(in.take(1));
      const int here = count_[n];
      if (code - here < first) return symbols_[static_cast<std::size_t>(index + code - first)];
      index += here;
      first = (first + here) << 1;
      code <<= 1;
    }
    throw Broken{};
  }

 private:
  std::array<std::uint16_t, kLongestCode + 1> count_{};
  std::array<std::uint16_t, kLiterals> symbols_{};
  std::ptrdiff_t used_ = 0;
};

constexpr std::array<std::uint16_t, 29> kLength{3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr std::array<std::uint8_t, 29> kLengthBits{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr std::array<std::uint16_t, kDistances> kFar{1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr std::array<std::uint8_t, kDistances> kFarBits{0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

struct Alphabets {
  Codes literals, distances;
};

const Alphabets& fixed() {
  static const Alphabets a = [] {
    std::array<std::uint8_t, kLiterals> l{};
    for (std::size_t s = 0; s < l.size(); ++s) l[s] = s < 144 ? 8 : s < 256 ? 9 : s < 280 ? 7 : 8;
    std::array<std::uint8_t, 32> d{};
    d.fill(5);
    return Alphabets{Codes(l), Codes(d)};
  }();
  return a;
}

Alphabets of_block(Bits& in) {
  constexpr std::array<std::uint8_t, 19> kOrder{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
  const std::size_t literals = in.take(5) + 257, distances = in.take(5) + 1, codes = in.take(4) + 4;
  if (literals > 286 || distances > kDistances) throw Broken{};
  std::array<std::uint8_t, 19> of_codes{};
  for (std::size_t i = 0; i < codes; ++i) of_codes[kOrder[i]] = static_cast<std::uint8_t>(in.take(3));
  const Codes lengths(of_codes);
  std::array<std::uint8_t, 286 + kDistances> all{};
  for (std::size_t i = 0; i < literals + distances;) {
    const auto s = lengths.next(in);
    if (s < 16) {
      all[i++] = static_cast<std::uint8_t>(s);
      continue;
    }
    if (s == 16 && i == 0) throw Broken{};
    const std::uint8_t again = s == 16 ? all[i - 1] : 0;
    const std::size_t times = s == 16 ? 3 + in.take(2) : s == 17 ? 3 + in.take(3) : 11 + in.take(7);
    if (i + times > literals + distances) throw Broken{};
    std::fill_n(all.begin() + static_cast<std::ptrdiff_t>(i), times, again);
    i += times;
  }
  if (all[256] == 0) throw Broken{};  // it could never end
  const std::span<const std::uint8_t> both(all);
  return {Codes(both.subspan(0, literals)), Codes(both.subspan(literals, distances))};
}

void unpack(Bits& in, const Alphabets& a, std::size_t most, std::string& out) {
  for (;;) {
    const auto s = a.literals.next(in);
    if (s == 256) return;
    if (s < 256) {
      if (out.size() == most) throw Broken{};
      out.push_back(static_cast<char>(s));
      continue;
    }
    if (s - 257 >= kLength.size()) throw Broken{};
    const std::size_t length = kLength[s - 257] + in.take(kLengthBits[s - 257]);
    const auto d = a.distances.next(in);
    if (d >= kDistances) throw Broken{};
    const std::size_t far = kFar[d] + in.take(kFarBits[d]);
    if (far > out.size() || most - out.size() < length) throw Broken{};
    for (std::size_t i = 0, from = out.size() - far; i < length; ++i) out.push_back(out[from + i]);
  }
}

}  // namespace

std::optional<std::string> inflate(std::string_view packed, std::size_t most) {
  try {
    Bits in(packed);
    std::string out;
    for (bool last = false; !last;) {
      last = in.take(1) != 0;
      const auto kind = in.take(2);
      if (kind == 0) {
        in.align();
        const auto size = in.bytes(4);
        const auto at = [&](std::size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(size[i])); };
        const std::size_t n = at(0) | at(1) << 8;
        if ((n ^ 0xFFFF) != (at(2) | at(3) << 8) || most - out.size() < n) return std::nullopt;
        out += in.bytes(n);
      } else if (kind == 1) {
        unpack(in, fixed(), most, out);
      } else if (kind == 2) {
        unpack(in, of_block(in), most, out);
      } else {
        return std::nullopt;
      }
    }
    if (!in.at_end()) return std::nullopt;
    return out;
  } catch (const Broken&) {
    return std::nullopt;
  }
}

}  // namespace kk::base
