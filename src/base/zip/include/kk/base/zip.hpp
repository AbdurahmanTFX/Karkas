#pragma once
// Writes a zip archive: deflate with the fixed codes, folders of any size (zip64), links of the system as links. Reads small ones of files alone,
// whoever packed them.
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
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

// The archive of these texts, path -> text. The same texts are the same bytes: no time stands in it.
std::string zip_text(const std::map<std::string, std::string>& files);

struct UnzipMost {
  std::size_t files = 200;
  std::size_t file = std::size_t{1} << 20;    // bytes of one, unpacked
  std::size_t all = std::size_t{2} << 20;     // of all together
};
// The files of an archive nobody vouches for, path -> bytes. Refused whole: one with a folder, a link, a password, zip64, a file outside of it or
// one name twice (large and small letters are one, as on Windows), and one that two programs could read in two ways: with bytes its list does
// not name, or files that say something else about themselves than the list does.
Result<std::map<std::string, std::string>> read_zip(std::string_view archive, const UnzipMost& most = {});

}  // namespace kk::base
