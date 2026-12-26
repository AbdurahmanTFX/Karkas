#include "kk/base/seal.hpp"

#include <fmt/format.h>
#include <monocypher-ed25519.h>
#include <monocypher.h>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>

namespace kk::base {

namespace {


constexpr std::array<std::uint32_t, 64> kRounds = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

void block(std::array<std::uint32_t, 8>& h, std::string_view bytes) {
  std::array<std::uint32_t, 64> w{};
  for (std::size_t i = 0; i < 16; ++i) {
    for (std::size_t k = 0; k < 4; ++k) w[i] = (w[i] << 8) | static_cast<unsigned char>(bytes[i * 4 + k]);
  }
  for (std::size_t i = 16; i < 64; ++i) {
    const auto s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    const auto s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  auto v = h;
  for (std::size_t i = 0; i < 64; ++i) {
    const auto s1 = std::rotr(v[4], 6) ^ std::rotr(v[4], 11) ^ std::rotr(v[4], 25);
    const auto ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
    const auto t1 = v[7] + s1 + ch + kRounds[i] + w[i];
    const auto s0 = std::rotr(v[0], 2) ^ std::rotr(v[0], 13) ^ std::rotr(v[0], 22);
    const auto maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
    v = {t1 + s0 + maj, v[0], v[1], v[2], v[3] + t1, v[4], v[5], v[6]};
  }
  for (std::size_t i = 0; i < 8; ++i) h[i] += v[i];
}

template <std::size_t N>
using Bytes = std::array<std::uint8_t, N>;

template <std::size_t N>
std::string hex(const Bytes<N>& bytes) {
  std::string out;
  for (const auto b : bytes) out += fmt::format("{:02x}", b);
  return out;
}

template <std::size_t N>
std::optional<Bytes<N>> unhex(std::string_view text) {
  if (text.size() != N * 2) return std::nullopt;
  const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
  Bytes<N> out{};
  for (std::size_t i = 0; i < N; ++i) {
    const int high = digit(text[2 * i]), low = digit(text[2 * i + 1]);
    if (high < 0 || low < 0) return std::nullopt;
    out[i] = static_cast<std::uint8_t>(high * 16 + low);
  }
  return out;
}

const std::uint8_t* bytes_of(std::string_view text) { return reinterpret_cast<const std::uint8_t*>(text.data()); }

// Both halves of a key; the secret one does not stay in the memory of the program.
struct Pair {
  Bytes<64> secret{};
  Bytes<32> open{};
  explicit Pair(Bytes<32> seed) { crypto_ed25519_key_pair(secret.data(), open.data(), seed.data()); }  // it wipes the seed
  Pair(const Pair&) = delete;
  Pair& operator=(const Pair&) = delete;
  ~Pair() { crypto_wipe(secret.data(), secret.size()); }
};

std::unexpected<Error> no_key() { return fail("seal", "a key to sign with has 64 digits, 0-9 and a-f"); }

}  // namespace

std::string sha256_hex(std::string_view text) {
  std::array<std::uint32_t, 8> h = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  const auto bits = static_cast<std::uint64_t>(text.size()) * 8;
  for (; text.size() >= 64; text.remove_prefix(64)) block(h, text.substr(0, 64));
  std::string last(text);
  last.push_back('\x80');
  while (last.size() % 64 != 56) last.push_back('\0');
  for (int shift = 56; shift >= 0; shift -= 8) last.push_back(static_cast<char>(bits >> shift));
  for (std::string_view rest = last; !rest.empty(); rest.remove_prefix(64)) block(h, rest.substr(0, 64));
  std::string out;
  for (const auto x : h) out += fmt::format("{:08x}", x);
  return out;
}

std::string new_secret() {
  std::random_device random;  // of the system: no pseudo-random numbers
  Bytes<32> seed{};
  for (std::size_t i = 0; i < seed.size(); i += 4) {
    const std::uint32_t x = random();
    for (std::size_t k = 0; k < 4; ++k) seed[i + k] = static_cast<std::uint8_t>(x >> (8 * k));
  }
  return hex(seed);
}

Result<std::string> public_key(std::string_view secret) {
  const auto seed = unhex<32>(secret);
  if (!seed) return no_key();
  return hex(Pair(*seed).open);
}

Result<std::string> sign(std::string_view secret, std::string_view text) {
  const auto seed = unhex<32>(secret);
  if (!seed) return no_key();
  const Pair pair(*seed);
  Bytes<64> signature{};
  crypto_ed25519_sign(signature.data(), pair.secret.data(), bytes_of(text), text.size());
  return hex(signature);
}

bool signed_by(std::string_view key, std::string_view text, std::string_view signature) {
  const auto k = unhex<32>(key);
  const auto s = unhex<64>(signature);
  return k && s && crypto_ed25519_check(s->data(), k->data(), bytes_of(text), text.size()) == 0;
}

}  // namespace kk::base
