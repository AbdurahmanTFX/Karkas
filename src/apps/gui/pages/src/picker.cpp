#include "kk/gui/picker.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cmath>

#include "kk/gui/anim.hpp"
#include "kk/gui/aside.hpp"
#include "kk/gui/brand.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/base/error.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/changes.hpp"
#include "kk/edit/import.hpp"
#include "kk/edit/init.hpp"
#include "kk/edit/notes.hpp"
#include "kk/models/connect_api.hpp"
#include "kk/models/discover.hpp"
#include "kk/project/config.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/widgets.hpp"

namespace fs = std::filesystem;

namespace kk::gui {

ProjectPicker::ProjectPicker(const fs::path& start, PickerMode mode, PickerKind kind) : mode_(mode), kind_(kind) {
  std::error_code ec;
  fs::path dir = start;
  if (dir.empty() || !fs::is_directory(dir, ec)) dir = base::home_dir();
  if (dir.empty() || !fs::is_directory(dir, ec)) dir = fs::current_path(ec);
  go(dir);
}

void ProjectPicker::go(const fs::path& dir_in) {
  std::error_code ec;
  fs::path dir = fs::weakly_canonical(dir_in, ec);
  if (ec || !fs::is_directory(dir, ec)) {
    error_ = std::string(tr("not a folder: ")) + dir_in.string();
    return;
  }
  dir_ = dir;
  entries_.clear();
  selected_ = -1;
  error_.clear();
  here_is_project_ = fs::exists(dir_ / "project.ksl", ec);
  for (auto it = fs::directory_iterator(dir_, fs::directory_options::skip_permission_denied, ec);
       !ec && it != fs::directory_iterator(); it.increment(ec)) {
    std::error_code e2;
    if (!it->is_directory(e2)) continue;
    auto name = it->path().filename().string();
    if (!show_hidden_ && name.starts_with(".")) continue;
    entries_.push_back(Entry{name, fs::exists(it->path() / "project.ksl", e2)});
    if (entries_.size() >= 5000) break;
  }
  if (ec) error_ = ec.message();
  std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
    if (a.project != b.project) return a.project;
    return base::to_lower(a.name) < base::to_lower(b.name);
  });
  path_ = dir_.string();
}

void ProjectPicker::look_at(const fs::path& dir) {
  if (look_ && look_->dir == dir) return;
  look_ = std::make_shared<Look>();
  look_->dir = dir;
  program_aside().start([look = look_](const Aside::Stopped&) {
    const bool c = edit::has_code(look->dir);
    const bool n = !c && edit::has_notes(look->dir);
    std::lock_guard lk(look->mu);
    look->code = c;
    look->notes = n;
    look->done = true;
  });
}

void ProjectPicker::create(const fs::path& target, bool notes, bool import_code) {
  making_ = std::async(std::launch::async, [target, notes, import_code]() -> Result<fs::path> {
    auto r = edit::init_project(target, "", notes ? edit::ProjectKind::Notes : edit::ProjectKind::Code);
    if (!r) return std::unexpected(r.error());
    // Populate [models.*] from any ready API key in env (no network; local servers and MCP clients are offered
    // by the scan when the project opens, ADR 0055).
    auto disc = models::discover({.project_root = target, .probe_local = false});
    if (const auto* best = disc.best_api()) {
      (void)models::apply_api_preset(target, *best);
      if (!r->notes && disc.has_claude_code()) {
        if (auto cfg = project::load_config(target)) (void)edit::write_claude_agents(target, *cfg);
      }
    }
    if (r->existing_code && import_code) {
      // Same as `karkas import`: files stay in place, and the cards are written at once or wait for a review.
      const auto cfg = project::load_config(target);
      const bool tool = cfg && cfg->tool();
      const auto plan = edit::plan_import(target, {.whole = !tool});
      if (plan && !plan->blocks.empty()) {
        const auto applied = tool && cfg->auto_approve ? edit::apply_diff(target, plan->diff) : Result<edit::ApplyResult>(kk::fail("import", "it waits for a review"));
        if (!applied || !applied->issues.empty()) {
          edit::ChangeStore store(target);
          (void)store.create("import", fmt::format("karkas import: {} blocks over {} existing files", plan->blocks.size(), plan->files.size()), plan->diff);
        }
      }
    }
    return target;
  });
}

void ProjectPicker::browser(float footer, std::optional<fs::path>* opened) {
  if (ui::icon_button("up", Icon::ArrowUp, tr("Parent folder"))) go(dir_.parent_path());
  ImGui::SameLine(0, 2);
  if (ui::icon_button("home", Icon::Home, tr("Home"))) go(base::home_dir());
  ImGui::SameLine(0, 2);
  bool hidden = show_hidden_;
  if (ui::icon_button("hidden", Icon::Eye, tr("Show hidden folders"), hidden)) {
    show_hidden_ = !show_hidden_;
    go(dir_);
  }
  ImGui::SameLine(0, 8);
  ImGui::SetNextItemWidth(-1);
  if (ImGui::InputText("##dir", &path_, ImGuiInputTextFlags_EnterReturnsTrue)) go(path_);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::BeginChild("dirs", ImVec2(0, -footer), ImGuiChildFlags_Borders);
  ImGui::PopStyleColor();
  const float fs_ = ImGui::GetFontSize();
  const float h = std::round(fs_ * 2.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 1));
  std::string enter;
  for (int i = 0; i < static_cast<int>(entries_.size()); ++i) {
    const auto& e = entries_[static_cast<std::size_t>(i)];
    ImGui::PushID(i);
    const ImVec2 a = ImGui::GetCursorScreenPos();
    const ImVec2 size(ImGui::GetContentRegionAvail().x, h);
    if (ImGui::InvisibleButton("dir", size)) selected_ = i;
    const bool twice = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (ImGui::IsItemVisible()) {
      auto* dl = ImGui::GetWindowDrawList();
      ui::row_highlight(dl, ImGui::GetItemID(), a, ImVec2(a.x + size.x, a.y + h), ImGui::IsItemHovered(), selected_ == i);
      const float y = a.y + (h - fs_) * 0.5f;
      if (e.project) {
        draw_logo(dl, ImVec2(a.x + fs_ * 1.2f, a.y + h * 0.5f), fs_ * 1.4f);
      } else {
        dl->AddText(ImVec2(a.x + fs_ * 0.7f, y), ImGui::GetColorU32(theme::col(theme::kTextMuted)), icon(Icon::Folder));
      }
      dl->AddText(ImVec2(a.x + fs_ * 2.4f, y), ImGui::GetColorU32(theme::col(theme::kText)), e.name.c_str());
    }
    if (twice) {
      if (e.project && mode_ != PickerMode::Create) {
        *opened = dir_ / e.name;
      } else {
        enter = e.name;
      }
    }
    ImGui::PopID();
  }
  ImGui::PopStyleVar();
  if (entries_.empty()) ui::muted("%s", tr("(no folders)"));
  ImGui::EndChild();
  if (!enter.empty()) go(dir_ / enter);
}

std::optional<fs::path> ProjectPicker::draw(bool* open) {
  std::optional<fs::path> chosen;
  const float fs_ = ImGui::GetFontSize();
  const char* head = mode_ == PickerMode::Create  ? (kind_ == PickerKind::Notes ? tr("New notes") : tr("New project"))
                     : mode_ == PickerMode::Import ? tr("Import project")
                                                  : tr("Open folder");
  const std::string title = std::string(head) + "###project_picker";
  if (!std::exchange(appeared_, true)) ImGui::OpenPopup(title.c_str());
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f, vp->WorkPos.y + vp->WorkSize.y * 0.48f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(std::min(vp->WorkSize.x * 0.92f, fs_ * 48), std::min(vp->WorkSize.y * 0.86f, fs_ * 38)), ImGuiCond_Appearing);
  bool shown = true;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(std::round(fs_ * 1.2f), std::round(fs_ * 1.0f)));
  ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::col(theme::kSideBg));
  const bool visible = ImGui::BeginPopupModal(title.c_str(), making_.valid() ? nullptr : &shown, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking);
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
  if (!visible) {
    *open = false;
    return chosen;
  }
  if (making_.valid()) {
    if (making_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
      auto r = making_.get();
      if (r) {
        chosen = *r;
      } else {
        error_ = r.error().message;
      }
    } else {
      const ImVec2 p = ImGui::GetWindowPos();
      const ImVec2 s = ImGui::GetWindowSize();
      draw_logo(ImGui::GetWindowDrawList(), ImVec2(p.x + s.x * 0.5f, p.y + s.y * 0.45f), fs_ * 4, static_cast<float>(std::fmod(ImGui::GetTime() * 0.45, 1.0)));
      ImGui::EndPopup();
      return chosen;
    }
  }
  const bool create_new = mode_ == PickerMode::Create;
  if (create_new || mode_ == PickerMode::Import) {
    // The other way to make a project: of the code there is, and back to an empty one.
    const Icon other_icon = create_new ? Icon::Import : Icon::Plus;
    const char* other = create_new ? tr("Import project") : tr("New project");
    const float iw = kind_ == PickerKind::Code ? ui::icon_button_width(other_icon, other) : 0.0f;
    const float end = ImGui::GetContentRegionMax().x;
    ImGui::AlignTextToFramePadding();
    if (create_new) {
      ui::muted("%s", tr("Name"));
      ImGui::SameLine(0, fs_);
      ImGui::SetNextItemWidth(end - ImGui::GetCursorPosX() - (iw > 0 ? iw + fs_ * 0.6f : 0.0f));
      if (std::exchange(focus_name_, false)) ImGui::SetKeyboardFocusHere();
      ImGui::InputText("##new_name", &name_);
    } else {
      ui::muted("%s", tr("Choose the folder with the code"));
    }
    if (iw > 0) {
      ImGui::SameLine(end - iw);
      if (ui::icon_button("other", other_icon, nullptr, false, other)) {
        mode_ = create_new ? PickerMode::Import : PickerMode::Create;
        focus_name_ = mode_ == PickerMode::Create;
        selected_ = -1;
        error_.clear();
      }
    }
    ImGui::Spacing();
  }
  std::optional<fs::path> opened;
  const float footer = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y * 2 + 2;
  browser(footer, &opened);
  if (opened) chosen = opened;
  // What the button does, and with which folder.
  fs::path target;
  if (create_new) {
    if (!base::trim(name_).empty()) target = dir_ / std::string(base::trim(name_));
  } else if (selected_ >= 0) {
    target = dir_ / entries_[static_cast<std::size_t>(selected_)].name;
  } else if (here_is_project_ || (dir_ != base::home_dir() && std::none_of(entries_.begin(), entries_.end(), [](const Entry& e) { return e.project; }))) {
    target = dir_;  // a folder of projects does not become one by a click on the button
  }
  std::error_code ec;
  std::string say = target.empty() ? std::string() : target.string();
  ImU32 color = theme::kTextMuted;
  bool ready = !target.empty();
  const bool project = !create_new && ready && fs::exists(target / "project.ksl", ec);
  bool has_code = false, has_notes = false;
  std::string label = create_new ? tr("Create") : mode_ == PickerMode::Import && !project ? tr("Import") : tr("Open");
  if (ready && !project && edit::project_id_from(target.filename().string()).empty()) {
    say = tr("The name must start with a letter");
    color = theme::kOrange;
    ready = false;
  } else if (create_new && ready && fs::exists(target, ec) && !fs::is_empty(target, ec)) {
    say = tr("This folder exists and is not empty");
    color = theme::kOrange;
    ready = false;
  } else if (!create_new && ready && !project) {
    look_at(target);
    std::lock_guard lk(look_->mu);
    has_code = look_->code;
    has_notes = look_->notes;
    if (mode_ != PickerMode::Import) {
      label = has_code ? tr("Import project") : tr("Create a project here");
    } else {
      ready = has_code;
      if (!look_->done) {
        anim::keep_moving();  // the answer comes from another thread
      } else if (!has_code) {
        say = tr("No code in this folder");
        color = theme::kOrange;
      }
    }
  }
  if (!error_.empty()) {
    say = error_;
    color = theme::kRed;
  }
  ImGui::Spacing();
  const std::string cancel = tr("Cancel");
  const float bw = ImGui::CalcTextSize(label.c_str()).x + fs_ * 2.4f;
  const float cw = ImGui::CalcTextSize(cancel.c_str()).x + fs_ * 2.0f;
  const float right = ImGui::GetContentRegionMax().x;
  ImGui::AlignTextToFramePadding();
  ImGui::TextColored(theme::col(color), "%s", ui::ellipsize_path(say, right - ImGui::GetCursorPosX() - bw - cw - fs_ * 1.5f).c_str());
  ImGui::SameLine(right - bw - cw - 8);
  if (ImGui::Button(cancel.c_str(), ImVec2(cw, 0))) shown = false;
  ImGui::SameLine(right - bw);
  ImGui::BeginDisabled(!ready);
  const bool enter = ready && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Enter) &&
                     !ImGui::IsWindowAppearing() && (create_new || !ImGui::IsAnyItemActive());
  if (ui::primary_button(label, ImVec2(bw, 0)) || enter) {
    error_.clear();
    if (project) {
      chosen = target;
    } else {
      create(target, create_new ? kind_ == PickerKind::Notes : has_notes || (!has_code && kind_ == PickerKind::Notes), has_code);
    }
  }
  ImGui::EndDisabled();
  if (chosen || !shown) {
    *open = false;
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
  return chosen;
}

}  // namespace kk::gui
