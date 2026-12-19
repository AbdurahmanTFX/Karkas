#include "kk/metrics/tokens.hpp"

namespace kk::metrics {

Tokens& Tokens::operator+=(const Tokens& o) {
  input += o.input;
  output += o.output;
  cache_write_5m += o.cache_write_5m;
  cache_write_1h += o.cache_write_1h;
  cache_read += o.cache_read;
  return *this;
}

}  // namespace kk::metrics
