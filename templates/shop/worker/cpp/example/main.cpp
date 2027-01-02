// Every ten seconds a report is made and sent. Making one fails for a moment now and then, and for a while the receiver does not answer.
// The blocks of the kit at work together: scheduler, job_queue, retry, circuit_breaker, outbox and logger. The example has its own clock.
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "circuit_breaker.hpp"
#include "job_queue.hpp"
#include "logger.hpp"
#include "outbox.hpp"
#include "retry.hpp"
#include "scheduler.hpp"

using Letter = outbox::Message<std::string>;

int main() {
  double now = 0;
  const auto clock = [&now] { return now; };
  std::vector<Letter> disk;  // what a file would hold
  std::vector<std::string> received;
  std::vector<std::string> written;  // the lines of the log
  int asked_in_vain = 0, made = 0;
  int kept = 0;             // jobs the queue still knew when they were done
  std::size_t fullest = 0;  // letters on the disk at most

  logger::Options how;
  how.now = [&now] { return std::to_string(static_cast<int>(now)) + " s"; };
  logger::Logger log([&written](const std::string& text) {
    written.push_back(text);
    std::puts(text.c_str());
  }, how);
  scheduler::Scheduler timers(clock);
  job_queue::JobQueue<std::string> jobs(3, 60, clock);  // attempts a job, seconds to answer
  circuit_breaker::CircuitBreaker line(2, 30, clock);
  outbox::Outbox<std::string> letters([&disk](const std::vector<Letter>& waiting) {
    disk = waiting;
    return true;
  });

  const auto receiver = [&](const std::string& message) {
    if (now >= 20 && now < 70) {
      ++asked_in_vain;
      return false;
    }
    received.push_back(message);
    return true;
  };
  const auto deliver = [&](const Letter& letter) {
    if (!line.allow()) return false;
    if (!receiver(letter.body)) {
      line.failure();
      log.log(logger::Level::Warn, "not sent", {{"id", std::to_string(letter.id)}, {"why", "no answer"}, {"token", "abc"}});
      return false;
    }
    line.success();
    log.log(logger::Level::Info, "sent", {{"id", std::to_string(letter.id)}, {"waiting", std::to_string(letters.waiting() - 1)}});
    return true;
  };
  const auto make = [](const std::string& job) {
    int calls = 0;
    std::string report;
    retry::Options patient;
    patient.attempts = 3;
    patient.sleep = [](double) {};
    retry::retry([&]() -> retry::Attempt {
      if (++calls == 1 && (job.ends_with('2') || job.ends_with('5'))) return {false, "the disk is busy"};
      report = job + " is made";
      return {true, ""};
    }, patient);
    return report;
  };

  timers.every(10, [&] { jobs.add("report " + std::to_string(++made)); });
  for (int looks = 0; now < 120 && looks < 100; ++looks) {
    const auto sleep = timers.run();
    while (const auto job = jobs.take()) {
      letters.add(make(job->job));
      kept += jobs.done(*job);
      fullest = std::max(fullest, disk.size());
    }
    letters.send(deliver);
    now += sleep.value_or(1);
  }

  std::printf("%zu reports came, %d calls got no answer, %zu jobs and %zu letters are left\n", received.size(), asked_in_vain, jobs.size(), letters.waiting());
  const auto lines = [&written](const char* word) { return std::ranges::count_if(written, [word](const std::string& text) { return text.find(word) != std::string::npos; }); };
  bool right = received.size() == 11 && asked_in_vain == 3 && kept == 11 && fullest == 8 && log.last() == written && lines(" info sent ") == 11 && lines("why=\"no answer\" token=***") == 3 && lines("abc") == 0 && jobs.size() + letters.waiting() + disk.size() == 0;
  for (std::size_t n = 0; right && n < received.size(); ++n) right = received[n] == "report " + std::to_string(n + 1) + " is made";
  if (right) return 0;
  std::puts("these blocks do not fit together");
  return 1;
}
