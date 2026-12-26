// A phone and a computer of Ann: the phone falls asleep, then she signs out everywhere.
#include <cstdio>
#include <string>

#include "sessions.hpp"

int main() {
  double now = 0;
  sessions::Sessions<std::string> all(30 * 60, 12 * 3600, [&now] { return now; });
  const auto phone = all.open("ann");
  const auto desk = all.open("ann");
  std::printf("a token has %zu signs, no two are the same: %s\n", phone.size(), phone != desk ? "yes" : "no");
  for (const double minutes : {20, 40}) {
    now = minutes * 60;
    all.find(desk);
  }
  const auto show = [&all](const char* what, const std::string& token) { std::printf("%s: %s\n", what, all.find(token).value_or("nobody").c_str()); };
  show("after 40 minutes the computer", desk);
  show("the phone", phone);
  show("somebody guesses", std::string(64, '0'));
  all.open("ann");
  std::printf("signed out everywhere: %d sessions\n", all.close_all("ann"));
  show("the computer", desk);
}
