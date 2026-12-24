#pragma once
// Dictionaries and claims for tests, written short (docs/adr/0095).
#include <doctest/doctest.h>

#include <string>
#include <string_view>
#include <utility>

#include "kk/base/text.hpp"
#include "kk/project/claim.hpp"
#include "kk/project/words.hpp"

namespace kk::test {

// The lines of a words.ksl without the first one; a line without a description gets one.
inline std::string words_ksl(std::string_view lines) {
  std::string text = "@words toy\n";
  for (const auto& line : base::split(lines, '\n')) {
    const auto l = std::string(base::trim(line));
    if (l.empty()) continue;
    text += l + (l.ends_with('"') ? "\n" : " \"for a test\"\n");
  }
  return text;
}

inline project::Words toy_words(std::string_view lines) {
  auto d = project::parse_words(words_ksl(lines), "words.ksl");
  REQUIRE_MESSAGE(d.has_value(), (d ? std::string() : d.error().str()));
  return project::Words(std::move(*d));
}

inline project::Claim claim(std::string_view text) {
  auto c = project::parse_claim(text);
  REQUIRE_MESSAGE(c.has_value(), std::string(text));
  return *c;
}

}  // namespace kk::test
