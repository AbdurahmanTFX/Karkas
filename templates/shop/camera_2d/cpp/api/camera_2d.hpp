#pragma once
// Says where the camera of a 2D game looks while it follows the player: rigid, with a lag or smooth.
//
//   camera_2d::Camera2D camera({.view = {320, 180}, .mode = camera_2d::Mode::smooth});
//   const auto at = camera.update(player.position, dt);  // draw everything moved by (160 - at.x, 90 - at.y)
#include <optional>

namespace camera_2d {

struct Vec2 {
  double x = 0, y = 0;
};

struct Level {
  double left = 0, top = 0, right = 0, bottom = 0;
};

enum class Mode {
  rigid,   // the player is always in the middle
  lag,     // stays behind the player and catches up at its own speed
  smooth,  // comes near the player without jerks
};

struct Settings {
  Vec2 view = {};           // width and height of the picture
  Mode mode = Mode::rigid;
  double lag = 80;          // mode lag: how far behind it may be
  double speed = 200;       // mode lag: how fast it catches up, a second
  double half_life = 0.15;  // mode smooth: seconds for half of the way, more than 0
  double change = 0.3;      // seconds from one mode to another
};

class Camera2D {
 public:
  explicit Camera2D(const Settings& settings = {});  // std::invalid_argument: a half life of 0

  void set_mode(Mode mode);
  // No level: no borders. They count from the next update on. std::invalid_argument: its right side is left of its left one.
  void set_bounds(const std::optional<Level>& level);
  // `dt`: seconds since the last call. The point of the world in the middle of the picture.
  Vec2 update(Vec2 player, double dt);
  // The same with the point of your library, anything with x and y: SDL_FPoint, sf::Vector2f, glm::vec2.
  template <class Point>
  Point update(Point player, double dt) {
    const Vec2 at = update(Vec2{static_cast<double>(player.x), static_cast<double>(player.y)}, dt);
    player.x = static_cast<decltype(player.x)>(at.x);
    player.y = static_cast<decltype(player.y)>(at.y);
    return player;
  }

 private:
  Vec2 follow(Vec2 player, double dt) const;
  Vec2 inside(Vec2 place) const;

  Settings settings_;
  std::optional<Level> level_;
  std::optional<Vec2> place_;  // where it looks, without the borders of the level; none: nothing was drawn yet
  Vec2 own_;                   // where the mode alone would look
  Vec2 rest_;                  // from there to where it looked when the mode changed
  double left_ = 0;            // seconds of the change
  bool new_ = false;
};

}  // namespace camera_2d
