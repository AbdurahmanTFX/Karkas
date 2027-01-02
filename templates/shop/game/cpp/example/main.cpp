// An arcade without a picture: every two seconds an enemy comes, twice a second the player shoots, the score is saved at the end.
// The blocks of the kit at work together: fixed_step, scheduler, object_pool, event_bus, state_machine and save_file.
#include <cstdio>
#include <filesystem>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "event_bus.hpp"
#include "fixed_step.hpp"
#include "object_pool.hpp"
#include "save_file.hpp"
#include "scheduler.hpp"
#include "state_machine.hpp"

namespace {

constexpr double kStep = 0.125;  // seconds

struct Shot {
  double height = 0;
};

class Game {
 public:
  explicit Game(const std::filesystem::path& file)
      : steps_(kStep),
        pool_(2, [] { return std::make_unique<Shot>(); }, [](Shot& shot) { shot.height = 0; }),
        state("menu", {{{"menu", "start"}, "play"}, {{"play", "pause"}, "pause"}, {{"pause", "go on"}, "play"}, {{"play", "end"}, "over"}},
              [this](const std::string& from, const std::string&, const std::string& to) { changed(from, to); }),
        timers_([this] { return time; }) {
    told_.on("hit", [this](int points) { count(points); });
    told_.on("over", [file](int score) { save_file::save(file, std::to_string(score)); });
    timers_.every(0.5, [this] { shoot(); });
    timers_.every(2, [this] { enemies_.push_back(4); });
    timers_.at(9, [this] { state.fire("end"); });
  }

  void frame(double seconds) {
    if (state.state() != "play") return;
    for (int n = steps_.advance(seconds); n > 0; --n) step();
  }

  std::size_t shots_made() const { return pool_.size(); }

  double time = 0;  // of the game: it stands still in a pause, and so do the timers
  std::vector<std::pair<double, std::string>> seen;  // what happened when
  int missed = 0;                                    // no shot was free

 private:
  void step() {
    time += kStep;
    timers_.run();
    std::erase_if(shots_, [this](Shot* shot) {
      shot->height += 8 * kStep;
      const bool hit = !enemies_.empty() && shot->height >= enemies_.front();
      if (hit) {
        enemies_.erase(enemies_.begin());
        told_.emit("hit", 10);
      }
      return (hit || shot->height > 10) && pool_.give(shot);
    });
  }

  void shoot() {
    if (auto* shot = pool_.take()) shots_.push_back(shot);
    else ++missed;  // all of them are in the air
  }

  void count(int points) {
    score_ += points;
    seen.emplace_back(time, "hit");
    std::printf("%.3f s: hit, %d points\n", time, score_);
  }

  void changed(const std::string& from, const std::string& to) {
    seen.emplace_back(time, to);
    std::printf("%.3f s: %s -> %s\n", time, from.c_str(), to.c_str());
    if (to == "over") told_.emit("over", score_);
  }

  int score_ = 0;
  std::vector<double> enemies_;  // their heights
  std::vector<Shot*> shots_;
  fixed_step::FixedStep steps_;
  object_pool::ObjectPool<Shot> pool_;
  event_bus::EventBus<int> told_;

 public:
  state_machine::StateMachine state;

 private:
  scheduler::Scheduler timers_;
};

}  // namespace

int main() {
  const auto file = std::filesystem::temp_directory_path() / ("game_example_" + std::to_string(std::random_device{}()) + ".txt");
  Game game(file);
  const bool early = game.state.fire("go on");  // there is no game yet: it is refused
  game.state.fire("start");
  double played = 0;
  for (int frames = 1; game.state.state() != "over" && frames < 1000; ++frames) {
    if (frames == 60) game.state.fire("pause");
    if (frames == 90) game.state.fire("go on");
    const double seconds = 0.015 * (1 + frames % 5);  // no two frames in a row take the same time
    if (game.state.state() == "play") played += seconds;
    game.frame(seconds);
  }
  const auto saved = save_file::load(file);
  std::filesystem::remove(file);
  std::printf("saved: %s points, %zu shots were ever made, %d times none was free\n", saved.value_or("no").c_str(), game.shots_made(), game.missed);
  const std::vector<std::pair<double, std::string>> expected = {{0, "play"}, {2, "hit"}, {2.625, "pause"}, {2.625, "play"}, {4, "hit"}, {6, "hit"}, {8, "hit"}, {9, "over"}};
  if (!early && saved == "40" && game.seen == expected && game.shots_made() == 2 && game.missed == 5 && played >= game.time && played - game.time < kStep) return 0;
  std::puts("these blocks do not fit together");
  return 1;
}
