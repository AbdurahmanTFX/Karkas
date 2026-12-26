#pragma once
// A project, or one block of it, as a zip (docs/adr/0115): to keep, to send, to open somewhere else.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/zip.hpp"

namespace kk::edit {

struct ExportChoice {
  std::string block;        // "" = the project; else this block with everything inside it and the blocks it uses
  bool everything = false;  // the whole folder of the project: what git leaves out, the history and the build too
};

// What an archive would hold.
struct Outgoing {
  std::string name;                  // of the folder in it
  std::vector<std::string> files;    // from the root of the project, sorted
  std::uint64_t bytes = 0;
  std::vector<std::string> used;     // the blocks that come along because the chosen one uses them
  bool start = false;                // the block starts no program: a card that does goes along, a project needs one
  std::vector<std::string> secrets;  // files that look like keys or passwords: whoever sends it has to know
};
Result<Outgoing> going_out(const std::filesystem::path& root, const ExportChoice& choice);

// A name nobody has yet, beside the folder of the project: "game.zip", "game (2).zip".
std::filesystem::path export_file(const std::filesystem::path& root, const Outgoing& what);

using base::Zipped;
Result<Zipped> export_zip(const std::filesystem::path& root, const Outgoing& what, const std::filesystem::path& file, const base::ZipStep& step = {});

std::string size_text(std::uint64_t bytes);  // "1.2 MB"

}  // namespace kk::edit
