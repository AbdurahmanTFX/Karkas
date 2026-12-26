// The library of the internet before somebody looks into it (docs/adr/0118): whoever is signed in searches all of it, not only what lies on
// this computer since the last update.
#include <fmt/format.h>

#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

#include "app.hpp"
#include "kk/base/text.hpp"
#include "kk/models/http.hpp"
#include "kk/project/config.hpp"
#include "kk/shop/account.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/online.hpp"

namespace kk::cli {

namespace {

constexpr int kSeconds = 15;   // for one file: whoever waits for the answer asked for a block, not for the internet
constexpr int kAtOnce = 8;
constexpr std::size_t kNamed = 6;  // more new blocks than that are counted

}  // namespace

std::string fresh_library(const fs::path& root) {
  const auto cfg = project::load_config(root);
  if (!cfg) return {};  // whoever reads the project says so
  const std::string here = "library: only the blocks on this computer were looked through";
  if (cfg->shop.library.empty()) return here + ", the library in the internet is switched off ([shop] library of karkas.toml)";
  const auto who = shop::load_account();
  if (!who || who->address != cfg->shop.library) return here + ", nobody is signed in to the one in the internet: karkas library login";
  const auto http = models::web_transport();
  const auto now = shop::freshen([&](const std::string& url, std::size_t most) { return models::fetch_text(*http, url, most, kSeconds); }, shop::library_store(),
                                 {.address = cfg->shop.library, .keys = shop::library_keys(), .at_once = kAtOnce});
  if (!now) return here + ": " + now.error().message;
  auto text = fmt::format("library: as it is in the internet, catalogue {} of {}", now->serial, now->date);
  auto fresh = now->added;
  fresh.insert(fresh.end(), now->renewed.begin(), now->renewed.end());
  if (fresh.size() > kNamed) text += fmt::format(", {} blocks came just now", fresh.size());
  else if (!fresh.empty()) text += ", came just now: " + base::join(fresh, ", ");
  if (!now->problems.empty()) text += ", not brought: " + base::join(now->problems, "; ");
  return text;
}

void say_fresh_library(const fs::path& root) {
  static std::string said;
  const auto now = fresh_library(root);
  if (now.empty() || now == said) return;
  std::cerr << "· " << now << "\n";
  said = now;
}

}  // namespace kk::cli
