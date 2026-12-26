// A player runs through a level of 1000 x 300, the picture is 320 x 180. Two seconds in each mode.
#include <cstdio>

#include "camera_2d.hpp"

struct Point {  // the one of your drawing library
  float x, y;
};

int main() {
  using camera_2d::Mode;
  constexpr double dt = 1.0 / 60;
  camera_2d::Camera2D camera({.view = {320, 180}, .lag = 60, .speed = 100});
  camera.set_bounds(camera_2d::Level{0, 0, 1000, 300});
  Point player{0, 150};
  const char* names[] = {"rigid", "lag", "smooth"};
  for (const Mode mode : {Mode::rigid, Mode::lag, Mode::smooth}) {
    camera.set_mode(mode);
    for (int frame = 0; frame < 120; ++frame) {
      player.x += static_cast<float>(150 * dt);
      const Point place = camera.update(player, dt);
      if (frame % 40 == 39) std::printf("%-6s  player %4.0f  camera %4.0f, %.0f\n", names[static_cast<int>(mode)], player.x, place.x, place.y);
    }
  }
}
