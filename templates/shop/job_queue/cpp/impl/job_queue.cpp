#include "job_queue.hpp"

#include <chrono>

namespace job_queue {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

}  // namespace job_queue
