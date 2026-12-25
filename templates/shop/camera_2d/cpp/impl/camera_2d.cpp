#include "camera_2d.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace camera_2d {

namespace {

double between(double at, double first, double last, double size) {
  if (last - first < size) return (first + last) / 2;
  return std::clamp(at, first + size / 2, last - size / 2);
}

}  // namespace

Camera2D::Camera2D(const Settings& settings) : settings_(settings) {
  if (!(settings.half_life > 0)) throw std::invalid_argument("half_life must be more than 0");
}

void Camera2D::set_mode(Mode mode) {
  if (mode == settings_.mode) return;
  settings_.mode = mode;
  if (!place_) return;  // nothing was drawn in the old one
  own_ = *place_;
  new_ = true;
}

void Camera2D::set_bounds(const std::optional<Level>& level) {
  if (level && (level->right < level->left || level->bottom < level->top)) throw std::invalid_argument("a level goes from left to right and from top to bottom");
  level_ = level;
}

Vec2 Camera2D::update(Vec2 player, double dt) {
  dt = std::max(0.0, dt);
  if (!place_) {
    own_ = player;
    place_ = player;
    return inside(player);
  }
  own_ = follow(player, dt);
  if (new_) {
    rest_ = {place_->x - own_.x, place_->y - own_.y};
    left_ = settings_.change;
    new_ = false;
  }
  left_ = std::max(0.0, left_ - dt);
  const double part = left_ > 0 ? left_ / settings_.change : 0;
  place_ = Vec2{own_.x + rest_.x * part, own_.y + rest_.y * part};
  return inside(*place_);
}

Vec2 Camera2D::follow(Vec2 player, double dt) const {
  if (settings_.mode == Mode::rigid) return player;
  const double dx = player.x - own_.x;
  const double dy = player.y - own_.y;
  double behind = 0;  // the part of the way that is left
  if (settings_.mode == Mode::smooth) {
    behind = std::pow(0.5, dt / settings_.half_life);
  } else {
    const double way = std::hypot(dx, dy);
    const double left = std::min(settings_.lag, way - settings_.speed * dt);
    if (left > 0) behind = left / way;
  }
  return {player.x - dx * behind, player.y - dy * behind};
}

Vec2 Camera2D::inside(Vec2 place) const {
  if (!level_) return place;
  return {between(place.x, level_->left, level_->right, settings_.view.x), between(place.y, level_->top, level_->bottom, settings_.view.y)};
}

}  // namespace camera_2d
