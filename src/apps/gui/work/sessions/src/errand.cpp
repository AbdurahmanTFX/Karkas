#include "kk/gui/errand.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

#include "kk/base/process.hpp"
#include "kk/base/text.hpp"

namespace kk::gui {

namespace {

constexpr std::string_view kProgress = "· ";
constexpr std::string_view kWrong = "karkas: ";

double since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count(); }

}  // namespace

Errand::Errand(std::filesystem::path root, std::filesystem::path cli, std::function<void()> wake)
    : root_(std::move(root)), cli_(std::move(cli)), wake_(std::move(wake)) {}

Errand::~Errand() {
  stop();
  sweep(true);
}

void Errand::start(const std::vector<std::string>& args) {
  stop();
  sweep(false);
  auto job = std::make_unique<Job>();
  std::uint64_t number = 0;
  {
    const std::lock_guard lock(mu_);
    number = state_.count + 1;
    state_ = {.count = number, .running = true};
    began_ = std::chrono::steady_clock::now();
  }
  auto& mine = *job;
  jobs_.push_back(std::move(job));
  mine.thread = std::thread([this, &mine, number, args] { work(mine, number, args); });
}

void Errand::stop() {
  if (!jobs_.empty()) jobs_.back()->stop = true;
}

Errand::State Errand::state() const {
  const std::lock_guard lock(mu_);
  auto s = state_;
  if (s.running) s.seconds = since(began_);
  return s;
}

bool Errand::wait(std::chrono::milliseconds timeout) {
  const auto end = std::chrono::steady_clock::now() + timeout;
  while (state().running) {
    if (std::chrono::steady_clock::now() > end) return false;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return true;
}

void Errand::sweep(bool all) {
  std::erase_if(jobs_, [&](const auto& job) {
    if (!all && !job->over) return false;
    if (job->thread.joinable()) job->thread.join();
    return true;
  });
}

void Errand::work(Job& job, std::uint64_t number, const std::vector<std::string>& args) {
  base::RunOptions o;
  o.argv = {cli_.string(), "--project", root_.string()};
  o.argv.insert(o.argv.end(), args.begin(), args.end());
  o.cwd = root_;
  o.clean_env = false;  // the model it asks needs its key
  o.timeout = std::chrono::milliseconds(0);
  o.stop = [&job] { return job.stop.load(); };
  o.stop_time = std::chrono::seconds(2);
  std::string rest, answer, wrong;
  const auto line_came = [&](std::string_view line) {
    if (line.starts_with(kProgress)) {
      {
        const std::lock_guard lock(mu_);
        if (state_.count == number) state_.progress = line.substr(kProgress.size());
      }
      if (wake_) wake_();
    } else if (line.starts_with("{")) {
      answer = line;
    } else if (line.starts_with(kWrong)) {
      wrong = line.substr(kWrong.size());
    } else if (!base::trim(line).empty() && wrong.empty()) {
      wrong = base::trim(line);
    }
  };
  o.on_output = [&](std::string_view piece) {
    rest += piece;
    for (auto end = rest.find('\n'); end != std::string::npos; end = rest.find('\n')) {
      line_came(std::string_view(rest).substr(0, end));
      rest.erase(0, end + 1);
    }
  };
  const auto r = base::run(o);
  if (!rest.empty()) line_came(rest);
  {
    const std::lock_guard lock(mu_);
    if (state_.count == number) {
      state_.running = false;
      state_.seconds = since(began_);
      state_.stopped = job.stop;
      if (!r) state_.error = r.error().message;
      else if (state_.stopped) state_.error.clear();
      else if (r->ok() && !answer.empty()) state_.answer = std::move(answer);
      else state_.error = wrong.empty() ? "karkas ended with the code " + std::to_string(r->exit_code) : std::move(wrong);
    }
  }
  job.over = true;
  if (wake_) wake_();
}

}  // namespace kk::gui
