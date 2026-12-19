#pragma once
// Writing the files of a generation and asking what is there already.
#include <filesystem>
#include <string>
#include <string_view>

#include "kk/code/gen.hpp"
#include "kk/core/error.hpp"
#include "kk/core/schema.hpp"

namespace kk::code {

namespace fs = std::filesystem;

bool has_files(const fs::path& dir, std::string_view ext_set);

bool has_cpp(const fs::path& dir);

kk::Result<bool> write_if_changed(const fs::path& p, const std::string& content);

void record(GenResult& g, const core::Schema& s, const fs::path& p, bool changed);

}  // namespace kk::code
