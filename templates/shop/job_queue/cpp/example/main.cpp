// Three jobs; the letter always fails, and the worker with the picture falls silent once.
#include <cstdio>
#include <string>

#include "job_queue.hpp"

struct Job {
  std::string what;
  bool possible;
};

int main() {
  double now = 0;
  job_queue::JobQueue<Job> queue(2, 10, [&now] { return now; });
  queue.add({"shrink a picture", true});
  queue.add({"send a letter", false});
  queue.add({"put out a fire", true}, 5);
  bool silent = true;
  while (queue.size() > 0) {
    const auto taken = queue.take();
    if (!taken) {
      now += 10;
      std::puts("  ... nobody answered for 10 s");
      continue;
    }
    const bool vanishes = silent && taken->job.what.starts_with("shrink");
    std::printf("%s, attempt %d: %s\n", taken->job.what.c_str(), taken->attempt, vanishes ? "the worker is silent" : taken->job.possible ? "done" : "failed");
    if (vanishes) silent = false;
    else if (taken->job.possible) queue.done(*taken);
    else queue.failed(*taken);
  }
  for (const auto& job : queue.dead()) std::printf("given up: %s\n", job.what.c_str());
}
