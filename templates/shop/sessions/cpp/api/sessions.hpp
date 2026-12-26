#pragma once
// Remembers who is signed in by a random token, for a limited time. In memory, no locks.
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace sessions {

using Clock = std::function<double()>;  // seconds
using Tokens = std::function<std::string()>;

double steady_seconds();

// 32 bytes of std::random_device as hex digits: the random source of the system with GCC, Clang and MSVC. For another library look
// it up, a token somebody can guess is a door left open.
std::string random_token();

// User: any type that can be copied and compared, say a number or a name.
template <class User>
class Sessions {
 public:
  // A session ends `idle` seconds after its last use and `longest` seconds after it was opened.
  Sessions(double idle, double longest, Clock clock = steady_seconds, Tokens tokens = random_token)
      : idle_(idle), longest_(longest), clock_(std::move(clock)), tokens_(std::move(tokens)) {}

  // The token.
  std::string open(User user) {
    std::erase_if(sessions_, [this](const auto& entry) { return ended(entry.second); });
    auto token = tokens_();
    while (sessions_.contains(token)) token = tokens_();
    const double now = clock_();
    sessions_.emplace(token, Session{std::move(user), now, now});
    return token;
  }

  // Counts as a use.
  std::optional<User> find(const std::string& token) {
    const auto it = sessions_.find(token);
    if (it == sessions_.end()) return std::nullopt;
    if (ended(it->second)) {
      sessions_.erase(it);
      return std::nullopt;
    }
    it->second.used = clock_();
    return it->second.user;
  }

  bool close(const std::string& token) { return sessions_.erase(token) > 0; }

  // How many there were.
  int close_all(const User& user) {
    return static_cast<int>(std::erase_if(sessions_, [&](const auto& entry) { return entry.second.user == user; }));
  }

  std::size_t size() const { return sessions_.size(); }

 private:
  struct Session {
    User user;
    double opened, used;
  };

  bool ended(const Session& s) const {
    const double now = clock_();
    return now >= s.used + idle_ || now >= s.opened + longest_;
  }

  double idle_, longest_;
  Clock clock_;
  Tokens tokens_;
  std::unordered_map<std::string, Session> sessions_;
};

}  // namespace sessions
