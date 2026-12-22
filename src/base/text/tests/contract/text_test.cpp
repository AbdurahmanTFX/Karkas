#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <thread>

#include "kk/base/text.hpp"

using namespace kk;

namespace {

// Strict check of well-formed UTF-8 sequences (lengths only; enough for these tests).
bool valid_utf8(std::string_view s) {
  std::size_t i = 0;
  while (i < s.size()) {
    auto c = static_cast<unsigned char>(s[i]);
    std::size_t len = c < 0x80u ? 1 : (c & 0xE0u) == 0xC0u ? 2 : (c & 0xF0u) == 0xE0u ? 3 : (c & 0xF8u) == 0xF0u ? 4 : 0;
    if (len == 0 || i + len > s.size()) return false;
    for (std::size_t k = 1; k < len; ++k) {
      if ((static_cast<unsigned char>(s[i + k]) & 0xC0u) != 0x80u) return false;
    }
    i += len;
  }
  return true;
}

}  // namespace

TEST_CASE("text: identifiers and paths (4.2)") {
  CHECK(base::is_ident("ring"));
  CHECK(base::is_ident("a1_b"));
  CHECK_FALSE(base::is_ident("Ring"));
  CHECK_FALSE(base::is_ident("1a"));
  CHECK_FALSE(base::is_ident(""));
  CHECK(base::is_block_path("stream.ring"));
  CHECK_FALSE(base::is_block_path("stream..ring"));
  CHECK_FALSE(base::is_block_path(".ring"));
  CHECK(base::is_record_id("T-0042"));
  CHECK(base::is_record_id("C-3"));
  CHECK_FALSE(base::is_record_id("X-1"));
  CHECK_FALSE(base::is_record_id("T-"));
}

TEST_CASE("text: token estimate is in a sane range") {
  std::string_view s = "stream.ring  leaf  lock-free single-producer single-consumer ring of audio frames";
  auto t = base::estimate_tokens(s);
  CHECK(t >= 15);
  CHECK(t <= 40);
  CHECK(base::estimate_tokens("") == 0);
}

TEST_CASE("text: truncate_utf8 never cuts a multi-byte code point") {
  CHECK(base::truncate_utf8("", 0) == "");
  CHECK(base::truncate_utf8("abc", 10) == "abc");
  CHECK(base::truncate_utf8("abc", 2) == "ab");
  // "абвгд": five 2-byte code points. A cut inside "б" (3 bytes) steps back to its start.
  std::string cyr = "абвгд";
  CHECK(base::truncate_utf8(cyr, 3) == "а");
  // A cut that lands on a lead byte is already a boundary: nothing is dropped.
  CHECK(base::truncate_utf8(cyr, 4) == "аб");
  // ASCII, 2-, 3- and 4-byte code points: every cut is a valid prefix, as long as possible.
  std::string mixed = "a\xD0\xB0\xE2\x82\xAC\xF0\x9F\x98\x80z";  // a а € 😀 z
  for (std::size_t n = 0; n <= mixed.size() + 1; ++n) {
    auto cut = base::truncate_utf8(mixed, n);
    CAPTURE(n);
    CHECK(cut.size() <= n);
    CHECK(std::string_view(mixed).starts_with(cut));
    CHECK(valid_utf8(cut));
    CHECK(cut.size() + 3 >= std::min(n, mixed.size()));  // drops at most one incomplete code point
  }
  CHECK(base::truncate_utf8(mixed, 5) == "a\xD0\xB0");  // inside € (bytes 3..5)
  CHECK(base::truncate_utf8(mixed, 9) == "a\xD0\xB0\xE2\x82\xAC");  // inside 😀 (bytes 6..9)
}

TEST_CASE("text: to_ident makes KSL identifiers from C++ and file names") {
  CHECK(base::to_ident("ResolveCollision") == "resolve_collision");
  CHECK(base::to_ident("Update") == "update");
  CHECK(base::to_ident("getPosition") == "get_position");
  CHECK(base::to_ident("HTTPServer") == "http_server");
  CHECK(base::to_ident("ScreenToWorld") == "screen_to_world");
  CHECK(base::to_ident("audio_manager") == "audio_manager");
  CHECK(base::to_ident("2d-math") == "x2d_math");
  CHECK(base::to_ident("glibc_compat") == "glibc_compat");
  CHECK(base::to_ident("Vec2") == "vec2");
  CHECK(base::to_ident("__x__") == "x");
  CHECK(base::to_ident("") == "");
  CHECK(base::is_ident(base::to_ident("Draw_UI")));
}

TEST_CASE("text: base64 of bytes, with padding (ADR 0093)") {
  CHECK(base::base64("") == "");
  CHECK(base::base64("f") == "Zg==");
  CHECK(base::base64("fo") == "Zm8=");
  CHECK(base::base64("foobar") == "Zm9vYmFy");
  CHECK(base::base64(std::string("\x89PNG\r\n\x1a\n", 8)) == "iVBORw0KGgo=");
}
