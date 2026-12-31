#pragma once
// Does a piece that was cut out of old code still behave as others know it (docs/adr/0124)? The tests of its border say what it did; they are
// run against the code as it was before the task and against the present one.
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#include "kk/base/error.hpp"

namespace kk::build {

enum class AtBorder {
  Same,
  BadTest,     // fails on the code as it was: it says nothing about the change
  Changed,     // passed there and fails here
  NotCovered,  // `border none "<why>"`, or there is no code from before to ask
  NoTest       // `border wanted`
};

struct BorderState {
  std::string block;
  AtBorder is = AtBorder::NoTest;
  std::string output;     // the end of what the command wrote; of NotCovered: why
  bool accepted = false;  // Changed, and a person said that it is right so, for exactly this code and these tests
};

inline constexpr std::chrono::milliseconds kBorderTime{300'000};

// `blocks`: those of them with a line `border` are looked at. `since`: a snapshot (edit::take_snapshot). A command that is not done after
// `patience` counts as failed.
Result<std::vector<BorderState>> check_borders(const std::filesystem::path& root, const std::string& since, const std::vector<std::string>& blocks,
                                                   std::chrono::milliseconds patience = kBorderTime);
// A person accepts the behaviour the block has now.
VoidResult accept_border(const std::filesystem::path& root, const std::string& block);

}  // namespace kk::build
