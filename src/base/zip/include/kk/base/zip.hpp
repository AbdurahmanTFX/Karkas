#pragma once
// Writes a zip archive: deflate with the fixed codes, folders of any size (zip64), links of the system as links. It reads none.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::base {

struct ZipEntry {
  std::string name;            // in the archive, UTF-8 with '/'
  std::filesystem::path from;  // the file; a link goes in as the link it is
  std::string text = {};       // without a file: this
};

struct Zipped {
  std::size_t files = 0;
  std::uint64_t bytes = 0;  // of the archive
};

// Asked before each file with how many are done; no ends the work and leaves nothing behind.
using ZipStep = std::function<bool(std::size_t done)>;

// `file` must not be there yet. It gets its name when it is whole.
Result<Zipped> write_zip(const std::filesystem::path& file, const std::vector<ZipEntry>& entries, const ZipStep& step = {});

}  // namespace kk::base
