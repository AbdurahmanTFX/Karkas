#include "kk/models/machine.hpp"

#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

#include "kk/base/platform.hpp"
#include "kk/models/clients.hpp"

namespace kk::models {

namespace fs = std::filesystem;

std::optional<std::string> env_get(const DiscoverOptions& opts, std::string_view name) {
  if (name.empty()) return std::nullopt;
  if (opts.get_env) {
    auto v = opts.get_env(name);
    if (v && !v->empty()) return v;
    return std::nullopt;
  }
  const char* v = std::getenv(std::string(name).c_str());
  if (v != nullptr && *v != '\0') return std::string(v);
  return std::nullopt;
}

std::string exe_find(const DiscoverOptions& opts, const std::string& name) {
  if (name.empty()) return {};
  if (opts.find_exe) return opts.find_exe(name);
  return base::find_installed(name);  // in PATH, or where npm, fnm and the clients' installers put it (ADR 0084)
}

fs::path home_of(const DiscoverOptions& opts) {
  return opts.home ? *opts.home : base::home_dir();
}

fs::path config_home_of(const DiscoverOptions& opts) {
  return opts.config_home ? *opts.config_home : base::config_home();
}

}  // namespace kk::models
