// Four routes that are functions, and requests of every kind.
#include <cstdio>
#include <functional>
#include <map>
#include <string>
#include <utility>

#include "router.hpp"

int main() {
  using Params = std::map<std::string, std::string>;
  router::Router<std::function<std::string(const Params&)>> site;
  site.add("GET", "/notes", [](const Params&) { return "the list of notes"; });
  site.add("POST", "/notes", [](const Params&) { return "a new note is kept"; });
  site.add("GET", "/notes/{id}", [](const Params& p) { return "note " + p.at("id"); });
  site.add("GET", "/notes/new", [](const Params&) { return "an empty form"; });
  const std::pair<const char*, const char*> requests[] = {{"GET", "/notes"}, {"GET", "/notes/7"}, {"GET", "/notes/new"}, {"GET", "/notes/bread%20%26%20tea"}, {"DELETE", "/notes"}, {"GET", "/cats"}};
  for (const auto& [method, path] : requests) {
    const auto found = site.find(method, path);
    std::string answer = "404";
    if (found.route) {
      answer = "200 " + (*found.route)(found.params);
    } else if (!found.allowed.empty()) {
      answer = "405, there is";
      for (const auto& other : found.allowed) answer += " " + other;
    }
    std::printf("%s %s -> %s\n", method, path, answer.c_str());
  }
}
