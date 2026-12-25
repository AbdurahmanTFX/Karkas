#include "kk/gui/library_account.hpp"

#include <imgui.h>

#include <utility>

#include "kk/gui/state.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

const char* sent_text(const std::string& status) {
  if (status == "waiting") return tr("waits for the moderator");
  if (status == "approved") return tr("approved, waits for the signature");
  if (status == "returned") return tr("returned for repairs");
  if (status == "refused") return tr("refused");
  if (status == "taken_back") return tr("taken back by you");
  return tr("in the library");
}

LibraryAccount::LibraryAccount(State& s, std::function<std::string()> address, std::filesystem::path cli, std::filesystem::path file)
    : s_(s), address_(std::move(address)), file_(std::move(file)), errand_(s.root, cli, s.wake), signature_(s.root, std::move(cli), s.wake, file_.parent_path() / "library-signing.key") {}

void LibraryAccount::look() {
  looked_ = ImGui::GetTime();
  who_ = shop::load_account(file_);
  if (who_ && who_->address != address_()) who_.reset();  // of another library
  if (!who_) {
    sent_.clear();
    asked_ = false;
  }
}

void LibraryAccount::hear() {
  const auto is = errand_.state();
  now_.runs = is.running;
  if (is.running && now_.signs_in && now_.code.empty()) {
    // "BCDF-GHJK https://…": what login says on the way.
    if (const auto space = is.progress.find(' '); space != std::string::npos) {
      now_.code = is.progress.substr(0, space);
      page_ = is.progress.substr(space + 1);
      open_page();
    }
  }
  if (is.running || is.count == heard_) return;
  heard_ = is.count;
  now_ = {.error = is.stopped ? "" : is.error};
  page_.clear();
  look();
  if (is.error.empty() && !is.stopped && who_) {
    sent_ = shop::sent_from(is.answer);
    asked_ = true;
  }
}

const std::optional<shop::Account>& LibraryAccount::who() {
  hear();
  if (looked_ < 0 || ImGui::GetTime() - looked_ > 1) look();
  return who_;
}

const std::vector<shop::Sent>& LibraryAccount::sent() {
  if (who() && !asked_ && !now_.runs) ask();
  return sent_;
}

const LibraryAccount::Now& LibraryAccount::now() {
  hear();
  return now_;
}

void LibraryAccount::start(std::vector<std::string> args) {
  args.insert(args.begin(), "shop");
  args.emplace_back("--json");
  now_ = {.runs = true};
  errand_.start(args);
}

void LibraryAccount::sign_in() {
  start({"login"});
  now_.signs_in = true;
}

void LibraryAccount::sign_out(bool everywhere) { start(everywhere ? std::vector<std::string>{"logout", "--everywhere"} : std::vector<std::string>{"logout"}); }
void LibraryAccount::forget(const std::string& name) { start({"account", "--delete", name}); }
void LibraryAccount::choose_author(const std::string& name) { start({"author", name}); }
void LibraryAccount::take_back(int id) { start({"take-back", std::to_string(id)}); }
void LibraryAccount::hand_in(const std::string& node) { start({"send", node, "--mine"}); }

void LibraryAccount::ask() {
  asked_ = true;  // once, also when it fails
  start({"account"});
}

void LibraryAccount::stop() { errand_.stop(); }

void LibraryAccount::open_page() {
  if (!page_.empty()) s_.worker.open_link("", page_);
}

}  // namespace kk::gui
