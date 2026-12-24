#include "scheduler.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>
#include <vector>

namespace scheduler {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

Scheduler::Scheduler(Clock clock) : clock_(std::move(clock)) {}

int Scheduler::at(double time, Call call) {
  entries_[++last_] = {time, 0, std::move(call)};
  return last_;
}

int Scheduler::every(double period, Call call) {
  entries_[++last_] = {clock_() + period, period, std::move(call)};
  return last_;
}

bool Scheduler::cancel(int id) { return entries_.erase(id) > 0; }

std::optional<double> Scheduler::run() {
  const double now = clock_();
  std::vector<std::pair<double, int>> due;
  for (const auto& [id, e] : entries_) {
    if (e.time <= now) due.emplace_back(e.time, id);
  }
  std::sort(due.begin(), due.end());
  for (const auto& [time, id] : due) {
    const auto it = entries_.find(id);
    if (it == entries_.end()) continue;  // a call before it cancelled it
    const Call call = it->second.call;
    if (it->second.period > 0) {
      it->second.time += it->second.period * (std::floor((now - time) / it->second.period) + 1);  // the missed ones are left out
    } else {
      entries_.erase(it);
    }
    call();
  }
  std::optional<double> next;
  for (const auto& [id, e] : entries_) next = std::min(next.value_or(e.time), e.time);
  if (next) next = std::max(0.0, *next - clock_());
  return next;
}

}  // namespace scheduler
