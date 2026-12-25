#include "kk/gui/library_signature.hpp"

#include <fmt/format.h>
#include <imgui.h>

#include <algorithm>
#include <system_error>
#include <utility>

#include "kk/gui/i18n.hpp"

namespace kk::gui {

LibrarySignature::LibrarySignature(std::filesystem::path root, std::filesystem::path cli, std::function<void()> wake, std::filesystem::path key)
    : key_(std::move(key)), errand_(std::move(root), std::move(cli), std::move(wake)) {}

bool LibrarySignature::offered() {
  if (looked_ < 0 || ImGui::GetTime() - looked_ > 1) {
    looked_ = ImGui::GetTime();
    std::error_code none;
    there_ = std::filesystem::is_regular_file(key_, none);
  }
  return there_;
}

void LibrarySignature::start(std::vector<std::string> args) {
  args.insert(args.begin(), {"shop", "release", "--json", "--key", key_.string()});
  now_.runs = true;
  now_.error.clear();
  now_.done.clear();
  errand_.start(args);
}

void LibrarySignature::look() {
  now_ = {};
  ticked.clear();
  start({"--look"});
}

void LibrarySignature::sign() {
  asked_.clear();
  std::vector<std::string> args;
  for (const auto& b : now_.waits.blocks) {
    if (!ticked.contains(b.sha256)) continue;
    asked_.push_back(b);
    args.insert(args.end(), {"--yes", b.sha256});
  }
  if (asked_.empty()) return;
  now_.signs = true;
  start(std::move(args));
}

const LibrarySignature::Now& LibrarySignature::now() {
  const auto is = errand_.state();
  now_.runs = is.running;
  now_.block = is.running ? is.progress : "";
  if (is.running || is.count == heard_) return now_;
  heard_ = is.count;
  const bool signs = std::exchange(now_.signs, false);
  now_.error = is.stopped ? "" : is.error;
  if (is.stopped || !is.error.empty()) return now_;
  auto said = shop::waiting_from(is.answer);
  if (!signs) {
    now_.looked = true;
    now_.waits = std::move(said);
    for (const auto& b : now_.waits.blocks) {
      if (b.tests == "hold") ticked.insert(b.sha256);
    }
    return now_;
  }
  now_.waits.left.clear();
  now_.done = std::move(said.done);
  for (const auto& b : asked_) {
    const auto name = fmt::format("{} {}", b.name, b.version);
    if (!std::ranges::contains(now_.done, name)) {
      const auto why = std::ranges::find_if(said.left, [&](const auto& l) { return l.starts_with(name + ": "); });
      now_.waits.left.push_back(why != said.left.end() ? *why : name + ": " + tr("it does not wait for a signature any more"));
      if (why != said.left.end()) continue;
    }
    ticked.erase(b.sha256);
    std::erase_if(now_.waits.blocks, [&](const auto& w) { return w.sha256 == b.sha256; });
  }
  return now_;
}

}  // namespace kk::gui
