#pragma once
// The tokens of a run as they are priced (16.2).
#include <cstdint>

namespace kk::metrics {

struct Tokens {
  std::int64_t input = 0;
  std::int64_t output = 0;
  std::int64_t cache_write_5m = 0;
  std::int64_t cache_write_1h = 0;
  std::int64_t cache_read = 0;
  Tokens& operator+=(const Tokens& o);
  [[nodiscard]] std::int64_t cache_write() const { return cache_write_5m + cache_write_1h; }
};

}  // namespace kk::metrics
