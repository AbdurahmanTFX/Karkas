#include "file_rows.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace kk::gui {

std::vector<FileFolder> by_folder(const std::vector<std::string>& files, const std::string& dir) {
  std::vector<FileFolder> out;
  for (const auto& path : files) {
    const std::size_t from = path.starts_with(dir + "/") ? dir.size() + 1 : 0;
    const std::size_t slash = path.rfind('/');
    const bool deep = slash != std::string::npos && slash >= from;
    const std::string folder = deep ? path.substr(from, slash - from) : std::string();
    auto it = std::find_if(out.begin(), out.end(), [&](const FileFolder& f) { return f.name == folder; });
    if (it == out.end()) it = folder.empty() ? out.insert(out.begin(), FileFolder{}) : out.insert(out.end(), FileFolder{folder, {}});
    it->files.push_back({path, path.substr(deep ? slash + 1 : from)});
  }
  return out;
}

}  // namespace kk::gui
