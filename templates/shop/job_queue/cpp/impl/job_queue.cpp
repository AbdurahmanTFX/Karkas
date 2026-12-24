#include "job_queue.hpp"

#include <chrono>

namespace job_queue {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

JobQueue::JobQueue(int attempts, double time, Clock clock) : attempts_(attempts), time_(time), clock_(std::move(clock)) {}

int JobQueue::add(Job job, int urgency) {
  auto& e = entries_[++last_];
  e.job = std::move(job);
  e.urgency = urgency;
  wait(last_, e);
  return last_;
}

std::optional<Taken> JobQueue::take() {
  const double now = clock_();
  std::vector<int> lost;
  for (const auto& [id, e] : entries_) {
    if (!waiting_.contains(e.place) && now >= e.until) lost.push_back(id);
  }
  for (const int id : lost) again(id);
  if (waiting_.empty()) return std::nullopt;
  const int id = waiting_.begin()->second;
  waiting_.erase(waiting_.begin());
  auto& e = entries_.at(id);
  e.attempt += 1;
  e.until = now + time_;
  return Taken{id, e.attempt, e.job};
}

bool JobQueue::done(const Taken& taken) {
  if (!owns(taken)) return false;
  entries_.erase(taken.id);
  return true;
}

bool JobQueue::failed(const Taken& taken) {
  if (!owns(taken)) return false;
  again(taken.id);
  return true;
}

std::vector<Job> JobQueue::dead() const { return dead_; }

std::size_t JobQueue::size() const { return entries_.size(); }

void JobQueue::wait(int id, Entry& e) {
  e.place = {-e.urgency, ++turn_};
  waiting_[e.place] = id;
}

void JobQueue::again(int id) {
  auto& e = entries_.at(id);
  if (e.attempt < attempts_) return wait(id, e);
  dead_.push_back(std::move(e.job));
  entries_.erase(id);
}

bool JobQueue::owns(const Taken& taken) const {
  const auto it = entries_.find(taken.id);
  return it != entries_.end() && it->second.attempt == taken.attempt && !waiting_.contains(it->second.place);
}

}  // namespace job_queue
