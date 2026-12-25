#pragma once
// The files of a block as the inspector lists them: folder by folder, the names short enough for a narrow panel.
#include <string>
#include <vector>

namespace kk::gui {

struct FileRow {
  std::string path, name;  // from the root of the project, inside its folder
};
struct FileFolder {
  std::string name;  // inside the block's own folder ("" = that one), else from the root of the project
  std::vector<FileRow> files;
};

// `files` as the model has them, sorted; `dir` is the folder of the block. Its own files come first.
std::vector<FileFolder> by_folder(const std::vector<std::string>& files, const std::string& dir);

}  // namespace kk::gui
