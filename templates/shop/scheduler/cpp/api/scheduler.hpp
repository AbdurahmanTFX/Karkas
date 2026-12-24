#pragma once
// Calls things at their time and again every so often. The program calls run() and sleeps as long as it says. No threads, no locks.
#include <functional>
#include <map>
#include <optional>

namespace scheduler {

using Call = std::function<void()>;
using Clock = std::function<double()>;  // seconds

double steady_seconds();

class Scheduler {
 public:
  explicit Scheduler(Clock clock = steady_seconds);

  int at(double time, Call call);       // its number, for cancel(); the time of the clock
  int every(double period, Call call);  // for the first time after one period; more than 0 seconds
  bool cancel(int id);
  // Calls what is due; the seconds until the next call, nothing when there is none. An error of a call goes on, those behind it are
  // called by the next run().
  std::optional<double> run();

 private:
  struct Entry {
    double time;
    double period;  // 0: once
    Call call;
  };
  Clock clock_;
  std::map<int, Entry> entries_;
  int last_ = 0;
};

}  // namespace scheduler
