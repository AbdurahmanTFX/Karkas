// The list of a block's files in the inspector (docs/adr/0102).
#include <doctest/doctest.h>

#include <string>
#include <vector>

#include "file_rows.hpp"

using namespace kk::gui;

namespace {

std::string shown(const std::vector<FileFolder>& folders) {
  std::string out;
  for (const auto& f : folders) {
    out += "[" + f.name + "]";
    for (const auto& r : f.files) out += " " + r.name;
    out += "\n";
  }
  return out;
}

}  // namespace

TEST_CASE("files of a block: folder by folder, its own folder first, names without the way there") {
  const auto folders = by_folder({"src/apps/mcp/include/kk/apps/mcp_server.hpp", "src/apps/mcp/notes.py", "src/apps/mcp/src/errors.cpp", "src/apps/mcp/src/server.cpp"}, "src/apps/mcp");
  CHECK(shown(folders) == "[] notes.py\n[include/kk/apps] mcp_server.hpp\n[src] errors.cpp server.cpp\n");
  REQUIRE(folders.size() == 3);
  CHECK(folders[2].files[1].path == "src/apps/mcp/src/server.cpp");  // a click opens this one
}

TEST_CASE("files of an imported block lie elsewhere: their folders are named from the root") {
  CHECK(shown(by_folder({"lib/zip.c", "main.c", "src/apps/mcp2/x.cpp"}, "src/apps/mcp")) == "[] main.c\n[lib] zip.c\n[src/apps/mcp2] x.cpp\n");
  CHECK(by_folder({}, "src/apps/mcp").empty());
}
