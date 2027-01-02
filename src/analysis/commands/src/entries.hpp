#pragma once
// The entries of compile_commands.json as they stand there: a file compiled for several configurations has several.
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "kk/analysis/commands.hpp"

namespace kk::analysis {

struct Entry {
  std::filesystem::path file;  // absolute, as it is written
  CompileCommand command;
  bool release = false;
};
std::optional<std::vector<Entry>> entries_of(const std::string& text);

// base::normalize that asks the disk once for each path: hundreds of commands name the same folders.
class Places {
 public:
  const std::filesystem::path& at(const std::filesystem::path& p);

 private:
  std::unordered_map<std::string, std::filesystem::path> known_;
};
Told told_by(const CompileCommand& command, const std::filesystem::path& file, Places& places);

// What a command names may be a folder, a device without an end or gigabytes: then nothing.
std::optional<std::string> text_at(const std::filesystem::path& p);

}  // namespace kk::analysis
