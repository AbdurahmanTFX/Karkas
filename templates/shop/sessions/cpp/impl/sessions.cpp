#include "sessions.hpp"

#include <chrono>
#include <random>
#include <utility>

namespace sessions {

double steady_seconds() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string random_token() {
  std::random_device source;
  std::string token;
  while (token.size() < 64) {
    auto bits = source();
    for (int i = 0; i < 8; ++i, bits >>= 4) token += "0123456789abcdef"[bits & 15u];
  }
  return token;
}

Sessions::Sessions(double idle, double longest, Clock clock, Tokens tokens)
    : idle_(idle), longest_(longest), clock_(std::move(clock)), tokens_(std::move(tokens)) {}

std::string Sessions::open(User user) {
  std::erase_if(sessions_, [this](const auto& entry) { return ended(entry.second); });
  auto token = tokens_();
  while (sessions_.contains(token)) token = tokens_();
  const double now = clock_();
  sessions_[token] = {std::move(user), now, now};
  return token;
}

std::optional<User> Sessions::find(const std::string& token) {
  const auto it = sessions_.find(token);
  if (it == sessions_.end()) return std::nullopt;
  if (ended(it->second)) {
    sessions_.erase(it);
    return std::nullopt;
  }
  it->second.used = clock_();
  return it->second.user;
}

bool Sessions::close(const std::string& token) { return sessions_.erase(token) > 0; }

int Sessions::close_all(const User& user) {
  return static_cast<int>(std::erase_if(sessions_, [&](const auto& entry) { return entry.second.user == user; }));
}

std::size_t Sessions::size() const { return sessions_.size(); }

bool Sessions::ended(const Session& s) const {
  const double now = clock_();
  return now >= s.used + idle_ || now >= s.opened + longest_;
}

}  // namespace sessions
