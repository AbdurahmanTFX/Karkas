// A size that must be a number; then a file somebody changed by hand.
#include <algorithm>
#include <cstdio>
#include <string>

#include "settings.hpp"

int main() {
  const auto number = [](const std::string& s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); };
  settings::Settings all({{"size", {.standard = "12", .fits = number}}, {"theme", {.standard = "light", .fits = {}}}, {"sound", {.standard = "on", .fits = {}}}});
  const auto set = [&all](const char* name, const char* value) { std::printf("%s %s: %s\n", name, value, all.set(name, value) ? "yes" : "refused"); };
  set("size", "14");
  set("size", "-3");
  set("colour", "red");
  all.set("theme", "dark");
  all.reset("theme");
  std::printf("saved: %s", all.save().c_str());
  for (const auto& problem : all.load("size = big\ntheme = dark\nvolume = 3\n")) std::printf("in the file: %s\n", problem.c_str());
  for (const char* name : {"size", "theme", "sound"}) std::printf("now: %s = %s\n", name, all.get(name).c_str());
}
