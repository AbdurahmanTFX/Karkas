// Two places, three pages, and an entry that grows old.
#include <cstdio>
#include <string>

#include "cache.hpp"

int main() {
  double now = 0;
  cache::Cache<std::string, std::string> pages(2, 60, [&now] { return now; });
  const auto show = [&pages](const char* key) { std::printf("%s: %s\n", key, pages.get(key).value_or("nothing").c_str()); };
  pages.put("home", "<h1>Home</h1>");
  pages.put("news", "<h1>News</h1>");
  show("home");
  pages.put("shop", "<h1>Shop</h1>");
  show("news");  // nobody asked for it, so it had to go
  std::printf("kept: %zu\n", pages.size());
  now = 61;
  show("home");
  std::printf("kept after a minute: %zu\n", pages.size());
}
