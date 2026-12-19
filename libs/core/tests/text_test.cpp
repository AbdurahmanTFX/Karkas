#include <doctest/doctest.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <thread>

#include "kk/core/cancel.hpp"
#include "kk/core/config.hpp"
#include "kk/core/paths.hpp"
#include "kk/core/project_files.hpp"
#include "kk/core/schema.hpp"
#include "kk/core/text.hpp"
#include "kk/test/support.hpp"

using namespace kk::core;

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
  CHECK(is_ident("ring"));
  CHECK(is_ident("a1_b"));
  CHECK_FALSE(is_ident("Ring"));
  CHECK_FALSE(is_ident("1a"));
  CHECK_FALSE(is_ident(""));
  CHECK(is_block_path("stream.ring"));
  CHECK_FALSE(is_block_path("stream..ring"));
  CHECK_FALSE(is_block_path(".ring"));
  CHECK(is_record_id("T-0042"));
  CHECK(is_record_id("C-3"));
  CHECK_FALSE(is_record_id("X-1"));
  CHECK_FALSE(is_record_id("T-"));
}

TEST_CASE("text: token estimate is in a sane range") {
  std::string_view s = "stream.ring  leaf  lock-free single-producer single-consumer ring of audio frames";
  auto t = estimate_tokens(s);
  CHECK(t >= 15);
  CHECK(t <= 40);
  CHECK(estimate_tokens("") == 0);
}

TEST_CASE("text: truncate_utf8 never cuts a multi-byte code point") {
  CHECK(truncate_utf8("", 0) == "");
  CHECK(truncate_utf8("abc", 10) == "abc");
  CHECK(truncate_utf8("abc", 2) == "ab");
  // "абвгд": five 2-byte code points. A cut inside "б" (3 bytes) steps back to its start.
  std::string cyr = "абвгд";
  CHECK(truncate_utf8(cyr, 3) == "а");
  // A cut that lands on a lead byte is already a boundary: nothing is dropped.
  CHECK(truncate_utf8(cyr, 4) == "аб");
  // ASCII, 2-, 3- and 4-byte code points: every cut is a valid prefix, as long as possible.
  std::string mixed = "a\xD0\xB0\xE2\x82\xAC\xF0\x9F\x98\x80z";  // a а € 😀 z
  for (std::size_t n = 0; n <= mixed.size() + 1; ++n) {
    auto cut = truncate_utf8(mixed, n);
    CAPTURE(n);
    CHECK(cut.size() <= n);
    CHECK(std::string_view(mixed).starts_with(cut));
    CHECK(valid_utf8(cut));
    CHECK(cut.size() + 3 >= std::min(n, mixed.size()));  // drops at most one incomplete code point
  }
  CHECK(truncate_utf8(mixed, 5) == "a\xD0\xB0");  // inside € (bytes 3..5)
  CHECK(truncate_utf8(mixed, 9) == "a\xD0\xB0\xE2\x82\xAC");  // inside 😀 (bytes 6..9)
}

TEST_CASE("text: to_ident makes KSL identifiers from C++ and file names") {
  CHECK(to_ident("ResolveCollision") == "resolve_collision");
  CHECK(to_ident("Update") == "update");
  CHECK(to_ident("getPosition") == "get_position");
  CHECK(to_ident("HTTPServer") == "http_server");
  CHECK(to_ident("ScreenToWorld") == "screen_to_world");
  CHECK(to_ident("audio_manager") == "audio_manager");
  CHECK(to_ident("2d-math") == "x2d_math");
  CHECK(to_ident("glibc_compat") == "glibc_compat");
  CHECK(to_ident("Vec2") == "vec2");
  CHECK(to_ident("__x__") == "x");
  CHECK(to_ident("") == "");
  CHECK(is_ident(to_ident("Draw_UI")));
}
