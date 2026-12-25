// A server answers at the third attempt, another one never, and a wrong password is not tried again.
#include <cstdio>
#include <string>

#include "retry.hpp"

int main() {
  double waited = 0;
  retry::Options options;
  options.attempts = 4;
  options.sleep = [&waited](double seconds) { waited += seconds; };
  options.chance = [] { return 1.0; };
  const auto say = [&waited](const char* name, const retry::Outcome& o) {
    std::printf("%-6s %s after %d calls%s%s, waited %.1f s\n", name, o.ok ? "works" : "fails", o.attempts, o.ok ? "" : ": ", o.ok ? "" : o.error.c_str(), waited);
    waited = 0;
  };
  int calls = 0;
  say("slow", retry::retry([&calls] { return retry::Attempt{.ok = ++calls >= 3, .error = "no answer"}; }, options));
  say("dead", retry::retry([] { return retry::Attempt{.error = "no answer"}; }, options));
  say("strict", retry::retry([] { return retry::Attempt{.error = "wrong password", .final = true}; }, options));
}
