#pragma once
// RFC 1951 with the fixed codes, a piece at a time.
#include <cstdint>
#include <string>
#include <string_view>

namespace kk::base {

class Deflate {
 public:
  explicit Deflate(std::string& out) : out_(out) {}
  // Adds the piece as blocks of its own: packed, or as it is where packing makes it no smaller.
  void add(std::string_view piece);
  void finish();

 private:
  void bits(std::uint32_t value, int count);
  void code(std::uint32_t value, int count);  // a Huffman code: its first bit goes first
  void literal(unsigned symbol);
  void align();
  void stored(std::string_view piece);

  std::string& out_;
  std::uint64_t held_ = 0;
  int count_ = 0;
};

std::uint32_t crc32(std::uint32_t so_far, std::string_view piece);  // starts at 0

}  // namespace kk::base
