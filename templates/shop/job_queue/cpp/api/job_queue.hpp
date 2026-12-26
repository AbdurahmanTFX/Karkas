#pragma once
// Holds jobs for workers: the urgent first, a failed one again, a lost one to somebody else. In memory, no locks.
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace job_queue {

using Clock = std::function<double()>;  // seconds

double steady_seconds();

template <class Job>
struct Taken {
  int id;
  int attempt;  // 1 for the first
  Job job;
};

// Job: any type that can be copied; the queue keeps its own until the worker answers.
template <class Job>
class JobQueue {
 public:
  // A job is given at most `attempts` times; a worker has `time` seconds to answer.
  JobQueue(int attempts, double time, Clock clock = steady_seconds) : attempts_(attempts), time_(time), clock_(std::move(clock)) {}

  // Its number.
  int add(Job job, int urgency = 0) {
    const auto it = entries_.emplace(++last_, Entry{std::move(job), urgency, 0, 0, {}}).first;
    wait(last_, it->second);
    return last_;
  }

  std::optional<Taken<Job>> take() {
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
    return Taken<Job>{id, e.attempt, e.job};
  }

  // False: it was given to somebody else meanwhile.
  bool done(const Taken<Job>& taken) {
    if (!owns(taken)) return false;
    entries_.erase(taken.id);
    return true;
  }

  // The same; the job comes again or is dead.
  bool failed(const Taken<Job>& taken) {
    if (!owns(taken)) return false;
    again(taken.id);
    return true;
  }

  std::vector<Job> dead() const { return dead_; }       // every attempt was used
  std::size_t size() const { return entries_.size(); }  // waiting and taken

 private:
  struct Entry {
    Job job;
    int urgency;
    int attempt;
    double until;               // of the worker who has it
    std::pair<int, int> place;  // in waiting_
  };

  void wait(int id, Entry& e) {
    e.place = {-e.urgency, ++turn_};
    waiting_[e.place] = id;
  }

  void again(int id) {
    auto& e = entries_.at(id);
    if (e.attempt < attempts_) return wait(id, e);
    dead_.push_back(std::move(e.job));
    entries_.erase(id);
  }

  bool owns(const Taken<Job>& taken) const {
    const auto it = entries_.find(taken.id);
    return it != entries_.end() && it->second.attempt == taken.attempt && !waiting_.contains(it->second.place);
  }

  int attempts_;
  double time_;
  Clock clock_;
  int last_ = 0, turn_ = 0;
  std::map<int, Entry> entries_;                // waiting and taken
  std::map<std::pair<int, int>, int> waiting_;  // (-urgency, turn) -> id
  std::vector<Job> dead_;
};

}  // namespace job_queue
