#include "kk/gui/dialogs.hpp"

#include <fmt/format.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <expected>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/edit.hpp"
#include "kk/edit/init.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/marks.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"
#include "kk/project/model.hpp"
#include "kk/project/pins.hpp"
#include "kk/project/schema.hpp"

namespace fs = std::filesystem;

namespace kk::gui {

// --- edit dialogs: form → KSL diff preview → apply (14.6) -------------------------------------------

void Dialogs::draw(const Model& m) {
  // A form → KSL diff preview → apply. Labels above the fields, the main action highlighted.
  auto field = [](const char* label) {
    ui::muted("%s", label);
    ImGui::SetNextItemWidth(-1);
  };
  if (!s_.dialog.open.empty() && !ImGui::IsPopupOpen(title("Edit").c_str())) {
    ImGui::OpenPopup(title("Edit").c_str());
    s_.dialog.preview = false;
  }
  ui::dialog_size(ImVec2(30, 0), ImVec2(20, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 14));
  if (ImGui::BeginPopupModal(title("Edit").c_str(), nullptr)) {
    ui::dialog_keep_inside();
    auto close = [&] {
      s_.dialog.open.clear();
      ImGui::CloseCurrentPopup();
    };
    auto heading = [&](Icon ic, const std::string& text) {
      ImGui::TextColored(theme::accent(1.0f), "%s", icon(ic));
      ImGui::SameLine();
      ImGui::TextUnformatted(text.c_str());
      ImGui::Separator();
      ImGui::Spacing();
    };
    bool go = false;
    if (s_.dialog.open == "add_block") {
      heading(Icon::Plus, fmt::format(fmt::runtime(base::replace_all(tr("New block in %s"), "%s", "{}")),
                                      s_.dialog.target.empty() ? tr("the project") : s_.dialog.target));
      field(tr("name"));
      if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      go |= ImGui::InputText("##name", buf_name_, sizeof buf_name_, ImGuiInputTextFlags_EnterReturnsTrue);
      std::string kinds = std::string(tr_kind("group")) + '\0' + tr_kind("leaf") + '\0' + tr_kind("entry") + '\0' +
                          tr_kind("shared") + '\0' + '\0';
      field(tr("kind"));
      ImGui::Combo("##kind", &kind_, kinds.c_str());
      field(tr("purpose"));
      go |= ImGui::InputText("##purpose", buf_purpose_, sizeof buf_purpose_, ImGuiInputTextFlags_EnterReturnsTrue);
      field(tr("thread"));
      go |= ImGui::InputText("##thread", buf_thread_, sizeof buf_thread_, ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::Spacing();
      if (ui::primary_button(with_icon(Icon::Eye, tr("Preview"))) || go) {
        std::string parent = s_.dialog.target, name = buf_name_, purpose = buf_purpose_, thread = buf_thread_;
        auto kind = static_cast<project::BlockKind>(kind_);
        s_.worker.propose([=](const project::Schema& s) { return edit::op_add_block(s, parent, name, kind, purpose, thread); });
        s_.dialog.preview = true;
        back_to_ = s_.dialog.open;
        close();
      }
    } else if (s_.dialog.open == "add_port") {
      heading(Icon::Plus, fmt::format(fmt::runtime(base::replace_all(tr("New port of %s"), "%s", "{}")), s_.dialog.target));
      field(tr("dir"));
      ImGui::Combo("##dir", &dir_, "in\0out\0fn\0");
      if (dir_ != 2) {
        field(tr("name"));
        ImGui::InputText("##name", buf_name_, sizeof buf_name_);
      }
      field(dir_ == 2 ? tr("signature: name(params) -> R") : tr("type"));
      go |= ImGui::InputText("##spec", buf_spec_, sizeof buf_spec_, ImGuiInputTextFlags_EnterReturnsTrue);
      ImGui::Spacing();
      if (ui::primary_button(with_icon(Icon::Eye, tr("Preview"))) || go) {
        std::string id = s_.dialog.target, name = buf_name_, spec = buf_spec_;
        auto dir = static_cast<project::PortDir>(dir_);
        s_.worker.propose([=](const project::Schema& s) { return edit::op_add_port(s, id, dir, name, spec); });
        s_.dialog.preview = true;
        back_to_ = s_.dialog.open;
        close();
      }
    } else if (s_.dialog.open == "pin") {  // a standing instruction for the agents of the block (docs/adr/0059)
      heading(Icon::Pin, fmt::format(fmt::runtime(tr("Pin an instruction to {}")), s_.dialog.target));
      field(tr("instruction"));
      if (ImGui::IsWindowAppearing()) {
        pin_dialog_msg_.clear();
        ImGui::SetKeyboardFocusHere();
      }
      ImGui::SetNextItemWidth(-1);
      go |= ImGui::InputTextWithHint("##pin_text", tr("models only through the MeshForge API"),
                                     &pin_dialog_text_, ImGuiInputTextFlags_EnterReturnsTrue);
      if (s_.dialog.pin_group) ImGui::Checkbox(tr("also for the blocks inside"), &pin_dialog_nested_);
      field(tr("until (optional)"));
      ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
      ImGui::InputTextWithHint("##pin_until", tr("until T-NNNN"), &pin_dialog_until_);
      if (const int n = marks_.pins(s_.dialog.target); n > 0) {
        ui::muted("%s", fmt::format(fmt::runtime(tr("Pinned already: {}")), n).c_str());
      }
      if (!pin_dialog_msg_.empty()) ImGui::TextColored(theme::col(theme::kRed), "%s", pin_dialog_msg_.c_str());
      ImGui::Spacing();
      const bool empty = base::trim(pin_dialog_text_).empty();
      ImGui::BeginDisabled(empty);
      const bool pin_now = ui::primary_button(with_icon(Icon::Pin, tr("Pin"))) || (go && !empty);
      ImGui::EndDisabled();
      if (pin_now) {
        project::PinEntry p;
        p.text = std::string(base::trim(pin_dialog_text_));
        p.nested = s_.dialog.pin_group && pin_dialog_nested_;
        p.until = std::string(base::trim(pin_dialog_until_));
        auto schema = project::load_schema(s_.root);
        VoidResult r;
        if (!schema) {
          r = std::unexpected(schema.error());
        } else if (auto added = project::add_pin(*schema, s_.dialog.target, p); !added) {
          r = std::unexpected(added.error());
        } else {
          (void)edit::write_block_guides(*schema);  // the pins next to the code too, for agents that read files
          marks_.pins_changed();
        }
        if (r) {
          pin_dialog_text_.clear();
          pin_dialog_until_.clear();
          pin_dialog_nested_ = false;
          close();
        } else {
          pin_dialog_msg_ = r.error().message;
        }
      }
    } else if (s_.dialog.open == "rename" || s_.dialog.open == "merge" || s_.dialog.open == "split") {
      const char* head = s_.dialog.open == "rename" ? "Rename %s" : s_.dialog.open == "merge" ? "Merge %s into" : "Split %s";
      const char* label = s_.dialog.open == "rename" ? "new name" : s_.dialog.open == "merge" ? "merge into (block id)" : "new block name";
      heading(s_.dialog.open == "rename" ? Icon::Card : Icon::Changes, fmt::format(fmt::runtime(base::replace_all(tr(head), "%s", "{}")), s_.dialog.target));
      field(tr(label));
      if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      go |= ImGui::InputText("##name", buf_name_, sizeof buf_name_, ImGuiInputTextFlags_EnterReturnsTrue);
      if (s_.dialog.open == "split") {
        field(tr("ports to move (comma separated)"));
        ImGui::InputText("##spec", buf_spec_, sizeof buf_spec_);
      }
      ImGui::Spacing();
      if (ui::primary_button(with_icon(Icon::Eye, tr("Preview"))) || go) {
        std::string id = s_.dialog.target, name = buf_name_, spec = buf_spec_, what = s_.dialog.open;
        s_.worker.propose([=](const project::Schema& s) -> Result<edit::EditOp> {
          if (what == "rename") return edit::op_rename(s, id, name);
          if (what == "merge") return edit::op_merge(s, name, id);
          return edit::op_split(s, id, name, base::split(spec, ','));
        });
        s_.dialog.preview = true;
        back_to_ = s_.dialog.open;
        close();
      }
    }
    ImGui::SameLine();
    if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) close();
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
  if (s_.dialog.preview && (m.has_pending || !m.pending_error.empty()) && !ImGui::IsPopupOpen(title("KSL diff").c_str())) {
    ImGui::OpenPopup(title("KSL diff").c_str());
  }
  bool failed = !m.pending_error.empty();
  ui::dialog_size(failed ? ImVec2(30, 0) : ImVec2(42, 30), failed ? ImVec2(20, 0) : ImVec2(20, 8));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18, 14));
  if (ImGui::BeginPopupModal(title("KSL diff").c_str(), nullptr)) {
    ui::dialog_keep_inside();
    float footer = ImGui::GetFrameHeightWithSpacing() + 8;
    if (!m.pending_error.empty()) {
      ImGui::TextColored(theme::col(theme::kRed), "%s", icon(Icon::Error));
      ImGui::SameLine();
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(m.pending_error.c_str());
      ImGui::PopTextWrapPos();
    } else {
      ImGui::TextColored(theme::accent(1.0f), "%s", icon(Icon::Changes));
      ImGui::SameLine();
      ImGui::TextUnformatted(m.pending_title.c_str());
      ImGui::Separator();
      ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
      ImGui::BeginChild("pdiff", ImVec2(0, -footer), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
      ui::diff_text(m.pending_preview);
      ImGui::EndChild();
      ImGui::PopStyleColor();
    }
    bool can_apply = m.has_pending && m.pending_error.empty();
    if (!can_apply) ImGui::Spacing();
    if (can_apply && ui::primary_button(with_icon(Icon::Check, tr("Apply")))) {
      s_.worker.confirm();
      s_.dialog.preview = false;
      back_to_.clear();
      ImGui::CloseCurrentPopup();
    }
    // Back to the form it came from, filled as it was: a mistake (no purpose) is fixed there, not typed again.
    if (!back_to_.empty()) {
      if (can_apply) ImGui::SameLine();
      if (ImGui::Button(with_icon(Icon::Undo, tr("Back")).c_str())) {
        s_.worker.cancel();
        s_.dialog.preview = false;
        s_.dialog.open = std::exchange(back_to_, std::string());
        ImGui::CloseCurrentPopup();
      }
    }
    if (can_apply || !back_to_.empty()) ImGui::SameLine();
    if (ImGui::Button(tr("Close")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      s_.worker.cancel();
      s_.dialog.preview = false;
      back_to_.clear();
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar();
}

void Dialogs::draw_notes(const Model& m) {
  // A note made by "+ Note" opens in the editor once the model has it.
  if (!note_open_next_.empty() && book_.of(m, note_open_next_) != nullptr) {
    s_.select(note_open_next_);
    book_.open(m, note_open_next_);
    note_open_next_.clear();
  }
  if (s_.note_dialog.open.empty()) return;
  if (!ImGui::IsPopupOpen("###note_dialog")) ImGui::OpenPopup("###note_dialog");
  const char* head = s_.note_dialog.open == "add_note"    ? tr("New note")
                     : s_.note_dialog.open == "add_topic" ? tr("New topic")
                     : s_.note_dialog.open == "retitle"   ? tr("Rename")
                                                   : tr("Remove");
  ui::dialog_size(ImVec2(30, 0), ImVec2(18, 0));
  bool open = true;
  if (!ImGui::BeginPopupModal((std::string(head) + "###note_dialog").c_str(), &open)) {
    s_.note_dialog.open.clear();
    return;
  }
  ui::dialog_keep_inside();
  auto close = [&] {
    s_.note_dialog.open.clear();
    ImGui::CloseCurrentPopup();
  };
  if (s_.note_dialog.open == "remove") {
    const auto* b = m.snap->block(s_.note_dialog.target);
    bool topic = b != nullptr && b->kind == "group";
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28);
    ImGui::TextUnformatted(fmt::format(fmt::runtime(topic ? tr("Remove the topic \"{}\"?") : tr("Remove the note \"{}\"?")),
                                       book_.title(m, s_.note_dialog.target))
                               .c_str());
    const auto* n = book_.of(m, s_.note_dialog.target);
    bool own_file = n != nullptr && b != nullptr && n->file.starts_with(b->dir + "/");
    ui::muted("%s", topic ? tr("A topic is removed when it holds no notes.")
                          : own_file ? tr("Undo brings it back")
                                     : tr("The file stays, Undo brings the note back"));
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    if (ui::primary_button(with_icon(Icon::Trash, tr("Remove")), ImVec2(0, 0), ui::filled(theme::kRed))) {
      auto id = s_.note_dialog.target;
      s_.worker.apply_now([id](const project::Schema& s) { return edit::op_remove_block(s, id); });
      if (s_.req.selected == id) s_.select(project::parent_id(id));
      close();
    }
  } else {
    if (s_.note_dialog.open == "add_note" || s_.note_dialog.open == "add_topic") {
      ui::muted("%s", fmt::format(fmt::runtime(tr("in {}")), s_.note_dialog.target.empty() ? tr("the top level") : book_.title(m, s_.note_dialog.target)).c_str());
    }
    if (s_.note_dialog.focus) {
      ImGui::SetKeyboardFocusHere();
      s_.note_dialog.focus = false;
    }
    ImGui::SetNextItemWidth(-1);
    bool enter = ImGui::InputTextWithHint("##note_title", tr("title"), &s_.note_dialog.title, ImGuiInputTextFlags_EnterReturnsTrue);
    std::string title(base::trim(s_.note_dialog.title));
    bool bad = title.find_first_of("[]|\n") != std::string::npos;
    if (bad) ImGui::TextColored(theme::col(theme::kOrange), "%s", tr("Without [ ] and |"));
    ImGui::Spacing();
    ImGui::BeginDisabled(title.empty() || bad);
    bool go = ui::primary_button(with_icon(Icon::Check, s_.note_dialog.open == "retitle" ? tr("Save") : tr("Create"))) || (enter && !title.empty() && !bad);
    ImGui::EndDisabled();
    if (go) {
      if (s_.note_dialog.open == "retitle") {
        s_.worker.retitle_note(s_.note_dialog.target, title);
      } else {
        bool group = s_.note_dialog.open == "add_topic";
        auto parent = s_.note_dialog.target;
        auto id = book_.new_id(m, parent, title);
        auto name = project::last_segment(id);
        s_.worker.apply_now([=](const project::Schema& s) -> Result<edit::EditOp> {
          // A folder left by a removed note keeps its old text: a new note takes another name.
          std::string n = name;
          auto dir_of = [&](const std::string& nm) { return s.blocks_root() / project::id_to_rel_path(parent.empty() ? nm : parent + "." + nm); };
          for (int k = 2; fs::exists(dir_of(n)); ++k) n = name + "_" + std::to_string(k);
          auto op = edit::op_add_block(s, parent, n, group ? project::BlockKind::Group : project::BlockKind::Leaf, title);
          // Notes run in no thread.
          if (op) std::erase_if(op->diff, [](const project::DiffLine& l) { return l.text.starts_with("thread"); });
          return op;
        });
        if (!group) note_open_next_ = id;
      }
      close();
    }
  }
  ImGui::SameLine();
  if (ImGui::Button(tr("Cancel")) || ImGui::IsKeyPressed(ImGuiKey_Escape)) close();
  ImGui::EndPopup();
  if (!open) s_.note_dialog.open.clear();
}

}  // namespace kk::gui
