#pragma once
// Saves a text so that a failure in the middle never costs the file that was there: it is written aside and put in place in one step.
//
// Aside is <path>.tmp, the file before stays as <path>.bak. The standard library cannot make the disk write at once (fsync): after a power cut the newest
// save may be lost, the one before is not.
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

namespace save_file {

bool save(const std::filesystem::path& path, const std::string& text);  // false: it failed, the file is as it was

// The text; of the copy when the file is gone or `good` says no to it (false or an error); nothing when neither will do.
std::optional<std::string> load(const std::filesystem::path& path, const std::function<bool(const std::string&)>& good = {});

}  // namespace save_file
