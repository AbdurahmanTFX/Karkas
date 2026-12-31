#pragma once
// What is in a box of uncut code (docs/adr/0124): its folders, for the text views and the map in the window.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace kk::analysis {

class Index;

// `itself`: only the files right in it, those in its folders have rows of their own.
struct FolderRow {
  std::string path;  // "lib/common/"; "" = the project
  std::size_t files = 0;
  int lines = 0;
  bool itself = false;
};
// The folders of a block by path, at most `most`: the biggest ones are opened first, small ones stand for what is in them.
std::vector<FolderRow> folders_of(Index& idx, std::string_view block, std::size_t most = 40);
std::string folders_text(const std::vector<FolderRow>& rows);

}  // namespace kk::analysis
