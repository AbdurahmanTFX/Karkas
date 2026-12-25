// Simple stand-ins for the blocks sessions and rate_limiter and for a check of passwords.
#include <cstdio>
#include <map>
#include <optional>
#include <string>
#include <utility>

#include "login.hpp"

int main() {
  std::map<std::string, int> attempts;
  const login::Login door({
      .find_account = [](const std::string& name) { return name == "ann" ? std::optional(login::Account{"user 1", "stored:tea"}) : std::nullopt; },
      .check = [](const std::string& password, const std::string& stored) { return stored == "stored:" + password; },
      .open_session = [](const std::string& user) { return "token of " + user; },
      .wait = [&attempts](const std::string& name) { return ++attempts[name] <= 3 ? 0.0 : 30.0; },
      .nobody = "stored:?",
  });
  const std::pair<const char*, const char*> tries[] = {{" Ann ", "tea"}, {"ann", "coffee"}, {"bob", "tea"}, {"ann", "milk"}, {"ann", "tea"}};
  for (const auto& [name, password] : tries) {
    const auto answer = door.sign_in(name, password);
    std::printf("'%s' '%s': ", name, password);
    if (answer.token) std::puts(answer.token->c_str());
    else if (answer.wait > 0) std::printf("wait %.0f s\n", answer.wait);
    else std::puts("name or password is wrong");
  }
}
