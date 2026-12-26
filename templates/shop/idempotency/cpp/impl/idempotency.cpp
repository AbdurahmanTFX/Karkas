#include "idempotency.hpp"

#include <chrono>

namespace idempotency {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

}  // namespace idempotency
