#pragma once
// This machine as DiscoverOptions let it be seen: its variables, programs and folders, or the ones a test gives.
#include <optional>
#include <string>
#include <string_view>

#include "kk/models/clients.hpp"

namespace kk::models {

namespace fs = std::filesystem;

std::optional<std::string> env_get(const DiscoverOptions& opts, std::string_view name);

std::string exe_find(const DiscoverOptions& opts, const std::string& name);

fs::path home_of(const DiscoverOptions& opts);

fs::path config_home_of(const DiscoverOptions& opts);

}  // namespace kk::models
