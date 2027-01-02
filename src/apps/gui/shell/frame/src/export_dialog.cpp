#include "kk/gui/export_dialog.hpp"

#include "kk/gui/dialog_fit.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <filesystem>

#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/schema.hpp"
#include "kk/shop/packing.hpp"

namespace fs = std::filesystem;

namespace kk::gui {

namespace {

constexpr const char* kPopup = "###leaves";

template <class T>
bool ready(const std::future<T>& f) {
  return f.valid() && f.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

void wrapped(const std::string& text, ImVec4 color) {
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::PushTextWrapPos(0);
  ImGui::TextUnformatted(text.c_str());
  ImGui::PopTextWrapPos();
  ImGui::PopStyleColor();
}

// "1.2 MB" with the unit in the language of the window.
std::string size_of(std::uint64_t bytes) {
  const auto text = edit::size_text(bytes);
  const auto space = text.find(' ');
  return text.substr(0, space + 1) + tr(text.substr(space + 1).c_str());
}

// The first of them, and how many there are more.
std::string some_of(const std::vector<std::string>& names, std::size_t most) {
  if (names.size() <= most) return base::join(names, ", ");
  return base::join({names.begin(), names.begin() + static_cast<std::ptrdiff_t>(most)}, ", ") + " " + fmt::format(fmt::runtime(tr("and {} more")), names.size() - most);
}

fs::path path_of(const std::string& typed) {
  auto t = base::trim(typed);
  if (t.starts_with("~/")) return base::home_dir() / t.substr(2);
  return t;
}

}  // namespace

void ExportDialog::open_zip(std::string block) {
  if (writes_.valid()) return;
  shown_ = Shown::Zip;
  block_ = std::move(block);
  everything_ = false;
  named_ = false;
  file_.clear();
  done_.reset();
  count();
}

void ExportDialog::open_sending(const std::string& block) {
  if (writes_.valid()) return;
  shown_ = Shown::Sending;
  block_ = block;
  error_.clear();
  blocks_.clear();
  const auto s = project::load_schema(s_.root);
  if (!s) {
    error_ = s.error().message;
    return;
  }
  for (const auto* b : s->leaves_under(block)) blocks_.emplace_back(b->id, shop::refusal(*s, b->id));
  std::ranges::stable_partition(blocks_, [](const auto& b) { return b.second.empty(); });
}

void ExportDialog::count() {
  error_.clear();
  what_.reset();
  counts_ = std::async(std::launch::async, [root = s_.root, choice = edit::ExportChoice{.block = block_, .everything = everything_}] { return edit::going_out(root, choice); });
}

void ExportDialog::save() {
  const auto to = path_of(file_);
  if (!to.is_absolute()) {
    error_ = tr("Write the whole path, from the root or from ~/");
    return;
  }
  error_.clear();
  stop_ = false;
  packed_ = 0;
  writes_ = std::async(std::launch::async, [this, root = s_.root, what = *what_, to] {
    return edit::export_zip(root, what, to, [this](std::size_t done) {
      packed_ = done;
      return !stop_;
    });
  });
}

void ExportDialog::poll() {
  if (ready(counts_)) {
    auto r = counts_.get();
    if (r) what_ = std::move(*r);
    else error_ = r.error().message;
    if (what_ && !named_) file_ = edit::export_file(s_.root, *what_).string();
  }
  if (ready(writes_)) {
    auto r = writes_.get();
    if (r) done_ = *r;
    else if (r.error().code != "stopped") error_ = r.error().message;
  }
}

void ExportDialog::leave() {
  shown_ = Shown::Nothing;
  stop_ = true;
  ImGui::CloseCurrentPopup();
}

void ExportDialog::draw() {
  poll();
  if (shown_ == Shown::Nothing) return;
  const bool zip = shown_ == Shown::Zip;
  if (!ImGui::IsPopupOpen(kPopup)) ImGui::OpenPopup(kPopup);
  ui::dialog_size(ImVec2(zip ? 34.0f : 38.0f, 0), ImVec2(20, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 14));
  const auto title = std::string(zip ? tr("Export to zip") : tr("Send to the Karkas library")) + (block_.empty() ? "" : ": " + block_) + kPopup;
  if (ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking)) {
    ui::dialog_keep_inside();
    if (zip) draw_zip();
    else draw_sending();
    if (shown_ != Shown::Nothing && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) leave();
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
}

void ExportDialog::draw_zip() {
  if (done_) {
    draw_done();
    return;
  }
  const bool writing = writes_.valid();
  ImGui::BeginDisabled(writing);
  draw_choice();
  ImGui::EndDisabled();
  if (!error_.empty()) wrapped(error_, theme::col(theme::kRed));
  ImGui::Spacing();
  if (writing) {
    const auto all = what_ ? what_->files.size() : 0;
    ui::progress("packed", all == 0 ? 0.0f : static_cast<float>(packed_) / static_cast<float>(all), theme::kAccent);
    ImGui::Spacing();
    if (ImGui::Button(tr("Stop"))) stop_ = true;
    return;
  }
  ImGui::BeginDisabled(!what_ || base::trim(file_).empty());
  if (ui::primary_button(with_icon(Icon::Archive, tr("Save")))) save();
  ImGui::EndDisabled();
  ui::same_line_if_fits(ui::button_width(tr("Cancel")));
  if (ImGui::Button(tr("Cancel"))) leave();
}

void ExportDialog::draw_choice() {
  const auto muted = theme::col(theme::kTextMuted);
  if (what_) wrapped(fmt::format(fmt::runtime(tr("{} files, {} before packing")), what_->files.size(), size_of(what_->bytes)), theme::col(theme::kText));
  else wrapped(error_.empty() ? tr("Counting the files…") : " ", muted);
  if (what_ && !what_->used.empty()) wrapped(fmt::format(fmt::runtime(tr("Blocks it uses go along: {}")), some_of(what_->used, 8)), muted);
  if (block_.empty()) {
    ImGui::BeginDisabled(counts_.valid());
    if (ImGui::Checkbox(tr("The whole folder, with the history of git and the build"), &everything_)) count();
    ImGui::EndDisabled();
    if (!everything_) wrapped(tr("Without it the archive has what git keeps: nothing that .gitignore leaves out"), muted);
  }
  if (what_ && !what_->secrets.empty()) wrapped(with_icon(Icon::Warning, fmt::format(fmt::runtime(tr("These look like keys or passwords and go along: {}")), some_of(what_->secrets, 6))), theme::col(theme::kOrange));
  ImGui::Spacing();
  ui::muted("%s", tr("save as"));
  ImGui::SetNextItemWidth(-1);
  if (ImGui::InputText("##file", &file_)) named_ = true;
}

void ExportDialog::draw_done() {
  wrapped(with_icon(Icon::CheckCircle, fmt::format(fmt::runtime(tr("Saved: {} files, {}")), done_->files, size_of(done_->bytes))), theme::col(theme::kGreen));
  const auto to = path_of(file_);
  wrapped(to.string(), theme::col(theme::kText));
  ImGui::Spacing();
  if (ui::primary_button(with_icon(Icon::Folder, tr("Show in the folder")))) s_.worker.open_folder(to.parent_path().string());
  ui::same_line_if_fits(ui::button_width(tr("Close")));
  if (ImGui::Button(tr("Close"))) leave();
}

void ExportDialog::draw_sending() {
  const auto muted = theme::col(theme::kTextMuted);
  wrapped(tr("The library takes one block at a time. A block among your own ones opens there: its page says what it lacks and sends it to the moderator."), muted);
  ImGui::Spacing();
  if (!error_.empty()) wrapped(error_, theme::col(theme::kRed));
  const float fs = ImGui::GetFontSize();
  const auto fit = static_cast<std::size_t>(std::ranges::count_if(blocks_, [](const auto& b) { return b.second.empty(); }));
  if (fit == 0 && error_.empty()) wrapped(tr("None of these blocks can go as it is, the reasons stand below"), theme::col(theme::kOrange));
  // All of them where the window has the room; else the list scrolls, and the button under it stays.
  const float above = ImGui::GetCursorPosY(), below = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 3 + ImGui::GetStyle().WindowPadding.y * 2;
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, std::max(fs * 6, ImGui::GetMainViewport()->WorkSize.y * kDialogShare - above - below)));
  if (ImGui::BeginChild("blocks", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY)) {
    for (std::size_t i = 0; i < blocks_.size(); ++i) {
      const auto& [id, why] = blocks_[i];
      ImGui::PushID(id.c_str());
      if (i > 0) ImGui::Separator();
      const std::string name = block_.empty() || id == block_ ? id : id.substr(block_.size() + 1);
      const auto add = with_icon(Icon::Library, tr("Add to my blocks"));
      const float w = ui::button_width(add.c_str());
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(ui::ellipsize(name, std::max(fs * 4, ImGui::GetContentRegionAvail().x - (why.empty() ? w + fs : 0))).c_str());
      if (why.empty()) {
        ui::same_line_right(w);
        if (ImGui::Button(add.c_str())) {
          s_.worker.pack_block(id);
          s_.open_library();
          leave();
        }
      } else {
        wrapped(tr(why.c_str()), muted);
      }
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  ImGui::Spacing();
  if (shown_ != Shown::Nothing && ImGui::Button(tr("Close"))) leave();
}

}  // namespace kk::gui
