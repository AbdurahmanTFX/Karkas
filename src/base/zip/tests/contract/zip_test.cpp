// The writer of zip archives (zip.hpp): what it wrote is read back here by a small reader of its own.
#include <doctest/doctest.h>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/paths.hpp"
#include "kk/base/zip.hpp"
#include "kk/test/support.hpp"

using namespace kk;
namespace fs = std::filesystem;

namespace {

std::uint64_t number(std::string_view s, std::size_t at, int bytes) {
  std::uint64_t v = 0;
  for (int i = 0; i < bytes; ++i) v |= static_cast<std::uint64_t>(static_cast<unsigned char>(s.at(at + static_cast<std::size_t>(i)))) << (8 * i);
  return v;
}

// RFC 1951 without the codes a block brings along: the writer has none.
std::string inflate(std::string_view in) {
  static constexpr int kLength[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
  static constexpr int kLengthBits[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
  static constexpr int kFar[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
  std::string out;
  std::size_t at = 0;
  const auto bit = [&] {
    const auto b = static_cast<unsigned char>(in.at(at / 8)) >> (at % 8) & 1;
    ++at;
    return b;
  };
  const auto bits = [&](int n) {
    int v = 0;
    for (int i = 0; i < n; ++i) v |= bit() << i;
    return v;
  };
  const auto code = [&](int n, int v = 0) {
    for (int i = 0; i < n; ++i) v = v << 1 | bit();
    return v;
  };
  for (bool last = false; !last;) {
    last = bit() != 0;
    const int kind = bits(2);
    if (kind == 0) {
      at = (at + 7) / 8 * 8;
      const auto n = static_cast<std::size_t>(bits(16));
      REQUIRE(static_cast<std::size_t>(bits(16) ^ 0xFFFF) == n);
      out += in.substr(at / 8, n);
      at += n * 8;
      continue;
    }
    REQUIRE(kind == 1);
    for (;;) {
      int c = code(7), symbol = 0;
      if (c < 24) symbol = 256 + c;
      else if (c = code(1, c); c < 0xC0) symbol = c - 0x30;
      else if (c < 0xC8) symbol = 280 + c - 0xC0;
      else symbol = 144 + code(1, c) - 0x190;
      if (symbol == 256) break;
      if (symbol < 256) {
        out.push_back(static_cast<char>(symbol));
        continue;
      }
      const int length = kLength[symbol - 257] + bits(kLengthBits[symbol - 257]);
      const int d = code(5);
      const auto far = static_cast<std::size_t>(kFar[d] + bits(d < 4 ? 0 : d / 2 - 1));
      REQUIRE(far <= out.size());
      for (int i = 0; i < length; ++i) out.push_back(out[out.size() - far]);
    }
  }
  return out;
}

struct Read {
  std::string text;
  unsigned mode = 0;
};

std::map<std::string, Read> read_zip(const fs::path& file) {
  const auto z = *base::read_file(file);
  std::map<std::string, Read> out;
  const auto end = z.rfind("PK\x05\x06");
  REQUIRE(end != std::string::npos);
  auto n = number(z, end + 10, 2), at = number(z, end + 16, 4);
  if (n == 0xFFFF) {
    const auto far = number(z, end - 20 + 8, 8);
    REQUIRE(z.substr(far, 4) == "PK\x06\x06");
    n = number(z, far + 32, 8);
    at = number(z, far + 48, 8);
  }
  for (; n > 0; --n) {
    REQUIRE(z.substr(at, 4) == "PK\x01\x02");
    const auto packed = number(z, at + 20, 4), size = number(z, at + 24, 4), name = number(z, at + 28, 2), more = number(z, at + 30, 2);
    const auto head = number(z, at + 42, 4);
    REQUIRE(z.substr(head, 4) == "PK\x03\x04");
    CHECK(number(z, head + 14, 12) == number(z, at + 16, 12));  // both say the same sums and sizes
    const auto data = z.substr(head + 30 + number(z, head + 26, 2) + number(z, head + 28, 2), packed);
    auto text = number(z, at + 10, 2) == 8 ? inflate(data) : data;
    CHECK(text.size() == size);
    out[z.substr(at + 46, name)] = {std::move(text), static_cast<unsigned>(number(z, at + 38, 4) >> 16)};
    at += 46 + name + more;
  }
  return out;
}

std::string noise(std::size_t n) {
  std::string out;
  std::uint32_t x = 7;
  for (std::size_t i = 0; i < n; ++i) out.push_back(static_cast<char>((x = x * 1664525 + 1013904223) >> 24));
  return out;
}

}  // namespace

TEST_CASE("zip: what goes in comes out, whatever it is: empty, repeating, noise, longer than a piece") {
  const test::TempDir t;
  std::string code;
  for (int i = 0; i < 9000; ++i) code += "  const auto value" + std::to_string(i % 700) + " = take(" + std::to_string(i) + ");\n";
  const auto far = noise(32768);
  const std::map<std::string, std::string> files = {{"empty.txt", ""},
                                                    {"one", "a"},
                                                    {"same.txt", std::string(3000000, 'x')},
                                                    {"code.cpp", code},
                                                    {"noise.bin", noise(200000)},
                                                    {"far.bin", far + far + "end"},  // as far back as it can look
                                                    {"папка/письмо.txt", "привет"}};
  std::vector<base::ZipEntry> all;
  for (const auto& [name, text] : files) {
    test::write(t / "in" / name, text);
    all.push_back({"top/" + name, t / "in" / name});
  }
  all.push_back({"top/said.txt", {}, "no file at all"});
  const auto r = base::write_zip(t / "out.zip", all);
  REQUIRE_MESSAGE(r, r.error().message);
  CHECK(r->files == files.size() + 1);
  CHECK(r->bytes == fs::file_size(t / "out.zip"));
  CHECK(r->bytes < 200000 + 33500 + code.size() / 4 + 30000);
  const auto back = read_zip(t / "out.zip");
  CHECK(back.size() == files.size() + 1);
  CHECK(back.at("top/said.txt").text == "no file at all");
  for (const auto& [name, text] : files) CHECK_MESSAGE(back.at("top/" + name).text == text, name);
  CHECK_FALSE(fs::exists(t / "out.zip.part"));
}

TEST_CASE("zip: more files than the old form of an archive can count") {
  const test::TempDir t;
  test::write(t / "a", "a");
  std::vector<base::ZipEntry> all;
  for (int i = 0; i < 66000; ++i) all.push_back({std::to_string(i), t / "a"});
  REQUIRE(base::write_zip(t / "out.zip", all));
  const auto z = *base::read_file(t / "out.zip");
  const auto end = z.rfind("PK\x05\x06");
  CHECK(number(z, end + 10, 2) == 0xFFFF);
  const auto far = number(z, end - 20 + 8, 8);
  REQUIRE(z.substr(far, 4) == "PK\x06\x06");
  CHECK(number(z, far + 32, 8) == 66000);
}

TEST_CASE("zip: nothing is written over, nothing half done stays behind") {
  const test::TempDir t;
  test::write(t / "a", "a");
  test::write(t / "there.zip", "mine");
  CHECK_FALSE(base::write_zip(t / "there.zip", {{"a", t / "a"}}));
  CHECK(*base::read_file(t / "there.zip") == "mine");
  CHECK_FALSE(base::write_zip(t / "out.zip", {{"a", t / "a"}, {"b", t / "gone"}}));
  CHECK_FALSE(base::write_zip(t / "out.zip", {{"../a", t / "a"}}));
  CHECK_FALSE(base::write_zip(t / "out.zip", {{"/a", t / "a"}}));
  const auto stopped = base::write_zip(t / "out.zip", {{"a", t / "a"}, {"b", t / "a"}}, [](std::size_t done) { return done < 1; });
  REQUIRE_FALSE(stopped);
  CHECK(stopped.error().code == "stopped");
  CHECK_FALSE(fs::exists(t / "out.zip"));
  CHECK_FALSE(fs::exists(t / "out.zip.part"));
}

#ifndef _WIN32
TEST_CASE("zip: a program stays one that can be started, a link stays a link") {
  const test::TempDir t;
  test::write(t / "run.sh", "#!/bin/sh\n");
  fs::permissions(t / "run.sh", fs::perms::owner_all | fs::perms::group_read);
  fs::create_symlink("run.sh", t / "link");
  REQUIRE(base::write_zip(t / "out.zip", {{"run.sh", t / "run.sh"}, {"link", t / "link"}}));
  const auto back = read_zip(t / "out.zip");
  CHECK(back.at("run.sh").mode == 0100740);
  CHECK(back.at("link").mode == 0120777);
  CHECK(back.at("link").text == "run.sh");
}
#endif
