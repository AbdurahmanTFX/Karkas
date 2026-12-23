#pragma once
// Holds jobs for workers: the urgent first, a failed one again, a lost one to somebody else. In memory, no locks.
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace job_queue {

using Job = std::string;                // put the type of your project here
using Clock = std::function<double()>;  // seconds

double steady_seconds();

struct Taken {
  int id = 0;
  int attempt = 0;  // 1 for the first
  Job job;
};

class JobQueue {
 public:
  // A job is given at most `attempts` times; a worker has `time` seconds to answer.
  JobQueue(int attempts, double time, Clock clock = steady_seconds);

  int add(Job job, int urgency = 0);
  std::optional<Taken> take();
  bool done(const Taken& taken);    // false: it was given to somebody else meanwhile
  bool failed(const Taken& taken);  // the same; the job comes again or is dead
  std::vector<Job> dead() const;    // every attempt was used
  std::size_t size() const;         // waiting and taken

 private:
  struct Entry {
    Job job;
    int urgency = 0;
    int attempt = 0;
    double until = 0;               // of the worker who has it
    std::pair<int, int> place;      // in waiting_
  };
  void wait(int id, Entry& e);
  void again(int id);
  bool owns(const Taken& taken) const;

  int attempts_;
  double time_;
  Clock clock_;
  int last_ = 0, turn_ = 0;
  std::map<int, Entry> entries_;                 // waiting and taken
  std::map<std::pair<int, int>, int> waiting_;   // (-urgency, turn) -> id
  std::vector<Job> dead_;
};

}  // namespace job_queue
