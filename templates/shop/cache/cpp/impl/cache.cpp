#include "cache.hpp"

#include <chrono>

namespace cache {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

}  // namespace cache
