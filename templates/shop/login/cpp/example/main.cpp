// Signs in with the blocks sessions and rate_limiter beside it. There is no block for passwords in C++: the check is a stand-in.
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "login.hpp"
#include "rate_limiter.hpp"
#include "sessions.hpp"

int main() {
  sessions::Sessions<std::string> open(1800, 86400);
  rate_limiter::RateLimiter attempts(1.0 / 30, 3);
  const login::Login door({
      .find_account = [](const std::string& name) { return name == "ann" ? std::optional(login::Account{"user 1", "stored:tea"}) : std::nullopt; },
      .check = [](const std::string& password, const std::string& stored) { return stored == "stored:" + password; },
      .open_session = [&open](const std::string& user) { return open.open(user); },
      .wait = [&attempts](const std::string& name) { return attempts.take(name); },
      .nobody = "stored:?",
  });
  std::vector<std::string> users;
  const std::pair<const char*, const char*> tries[] = {{" Ann ", "tea"}, {"ann", "coffee"}, {"bob", "tea"}, {"ann", "milk"}, {"ann", "tea"}};
  for (const auto& [name, password] : tries) {
    const auto answer = door.sign_in(name, password);
    users.push_back(answer.token ? open.find(*answer.token).value_or("") : "");
    std::printf("'%s' '%s': ", name, password);
    if (!users.back().empty()) std::puts(users.back().c_str());
    else if (answer.wait > 0) std::printf("wait %.0f s\n", answer.wait);
    else std::puts("name or password is wrong");
  }
  if (users == std::vector<std::string>{"user 1", "", "", "", ""}) return 0;
  std::puts("these blocks do not fit together");
  return 1;
}
