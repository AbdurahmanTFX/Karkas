// A ball of a world where y goes up, drawn in a window; a click in the window, found in a small map of the same level.
#include <cstdio>
#include <initializer_list>

#include "coordinates.hpp"

struct Point {
  float x, y;
};

int main() {
  const coordinates::Size window{800, 600}, map{160, 120};
  for (const float height : {0.0f, 150.0f, 600.0f}) {
    const auto at = coordinates::flip_y(Point{400, height}, window.height);
    std::printf("the ball is %.0f above the ground: draw it at %.0f, %.0f\n", height, at.x, at.y);
  }
  const Point click{600, 150};
  const auto at = coordinates::from_share(coordinates::to_share(click, window), map);
  std::printf("a click at %.0f, %.0f is at %.0f, %.0f of the map\n", click.x, click.y, at.x, at.y);
}
