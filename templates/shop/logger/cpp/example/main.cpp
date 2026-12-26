// A sign-in is written without its password; after an error the last lines are at hand.
#include <cstdio>
#include <string>

#include "logger.hpp"

int main() {
  using logger::Level;
  logger::Options options;
  options.now = [] { return std::string("2026-01-31T09:30:00Z"); };
  logger::Logger log([](const std::string& line) { std::puts(line.c_str()); }, options);
  log.log(Level::Debug, "asking the database");  // below the level: only kept
  log.log(Level::Info, "signed in", {{"user", "ann"}, {"password", "hunter2"}});
  log.log(Level::Info, "a visitor writes\n2026-01-31T09:30:01Z info all is well");
  log.log(Level::Error, "cannot save", {{"file", "notes 1.txt"}});
  std::puts("for the report:");
  for (const auto& line : log.last()) std::printf("  %s\n", line.c_str());
}
