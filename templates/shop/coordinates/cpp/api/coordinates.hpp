#pragma once
// Turns a point of a picture: y up or down, units of the picture or parts of its size. Point: anything with x and y, yours or that of a
// library: SDL_FPoint, sf::Vector2f, glm::vec2.
//
//   const auto at = coordinates::flip_y(body.position, 600);  // from a world where y goes up to a window 600 high
#include <stdexcept>
#include <type_traits>

namespace coordinates {

struct Size {
  double width = 0, height = 0;
};

// The same place in a picture of this height with y going the other way.
template <class Point>
Point flip_y(Point place, double height) {
  place.y = static_cast<decltype(place.y)>(height - static_cast<double>(place.y));
  return place;
}

namespace detail {
inline constexpr const char* kNoSize = "a picture without width or height has no parts";
template <class Point>
constexpr void takes_fractions() {
  static_assert(std::is_floating_point_v<decltype(Point::x)>, "parts of a picture are fractions: give a point of float or double");
}
}  // namespace detail

// The place as parts of width and height, 0 to 1 inside of the picture. std::invalid_argument: a picture without a size.
template <class Point>
Point to_share(Point place, const Size& size) {
  detail::takes_fractions<Point>();
  if (!(size.width > 0 && size.height > 0)) throw std::invalid_argument(detail::kNoSize);
  place.x = static_cast<decltype(place.x)>(place.x / size.width);
  place.y = static_cast<decltype(place.y)>(place.y / size.height);
  return place;
}

// The place at these parts of a picture of this size.
template <class Point>
Point from_share(Point share, const Size& size) {
  detail::takes_fractions<Point>();
  if (!(size.width > 0 && size.height > 0)) throw std::invalid_argument(detail::kNoSize);
  share.x = static_cast<decltype(share.x)>(share.x * size.width);
  share.y = static_cast<decltype(share.y)>(share.y * size.height);
  return share;
}

}  // namespace coordinates
