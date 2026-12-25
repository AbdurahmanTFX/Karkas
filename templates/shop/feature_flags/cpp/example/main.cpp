// A new page for more and more of a thousand users; whoever saw it once goes on seeing it.
#include <cstdio>
#include <set>
#include <string>

#include "feature_flags.hpp"

int main() {
  feature_flags::FeatureFlags flags;
  std::set<std::string> before;
  for (const double share : {0.0, 0.1, 0.5, 1.0}) {
    flags.set("new_page", share);
    std::set<std::string> now;
    for (int n = 0; n < 1000; ++n) {
      if (const auto user = "user" + std::to_string(n); flags.enabled("new_page", user)) now.insert(user);
    }
    int lost = 0;
    for (const auto& user : before) lost += now.contains(user) ? 0 : 1;
    std::printf("share %-4g %4zu users, %d lost it\n", share, now.size(), lost);
    before = now;
  }
  std::printf("a flag nobody set: %s\n", flags.enabled("old_page", "user1") ? "on" : "off");
}
