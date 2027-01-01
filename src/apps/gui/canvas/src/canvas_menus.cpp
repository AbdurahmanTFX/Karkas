#include "canvas_menus.hpp"

#include <fmt/format.h>
#include <imgui_node_editor.h>

#include <algorithm>

#include "kk/gui/canvas.hpp"
#include "kk/gui/design.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/sketch_layer.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"

namespace ed = ax::NodeEditor;

namespace kk::gui {

namespace {

constexpr std::size_t kShownLinks = 30;  // in the menu of a line

bool item(Icon i, const char* text) { return ImGui::MenuItem(with_icon(i, text).c_str()); }

void danger(auto&& items) {
  ImGui::PushStyleColor(ImGuiCol_Text, theme::col(theme::kRed));
  items();
  ImGui::PopStyleColor();
}

void hint(Icon i, const char* text) { ImGui::TextDisabled("%s", with_icon(i, text).c_str()); }

void locked_hint(const State& s) {
  ImGui::Separator();
  hint(Icon::Lock, s.only_looks() ? tr("Only to look at") : tr("The schema is locked"));
}

std::string link_label(const LinkDesc& l) {
  if (l.kind == "data" || l.kind == "event") return fmt::format("{}:{} → {}:{}", l.src_block, l.src_port, l.dst_block, l.dst_port);
  if (l.kind == "call") return fmt::format("{}()", l.dst_port);
  if (l.kind == "handed") return fmt::format("{} → {}", l.src_block, l.dst_block);
  return l.kind + " " + l.dst_block;
}

}  // namespace

void CanvasMenus::open(const Frame& f, const Lines& lines) {
  if (lines.own_under_mouse() && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId)) {
    open_line_menu(*lines.under_mouse());
    ignore_empty_ = 3;  // the editor saw a right click on its background there
  }
  if (ignore_empty_ > 0) {
    --ignore_empty_;
    (void)ed::ShowBackgroundContextMenu();
    return;
  }
  // The editor takes every right click of the window for one on its background: over a panel or a tab the menu is theirs.
  if (!f.hovered) return;
  if (ed::NodeId node; ed::ShowNodeContextMenu(&node)) {
    if (auto sketched = layer_.drawn.nodes.find(node.Get()); sketched != layer_.drawn.nodes.end() && !f.locked) {
      layer_.menu_of(sketched->second);
      ImGui::OpenPopup("sketch_menu");
      return;
    }
    if (auto drawn = f.pins.blocks.find(node.Get()); drawn != f.pins.blocks.end()) {
      s_.dialog.target = drawn->second;
      ImGui::OpenPopup("node_menu");
      return;
    }
  }
  if (ed::LinkId link; ed::ShowLinkContextMenu(&link)) {
    if (const auto* line = lines.find(link.Get())) {
      open_line_menu(*line);
      return;
    }
  }
  if (ed::ShowBackgroundContextMenu()) {
    empty_at_ = ed::ScreenToCanvas(ImGui::GetMousePos());  // the popup's own record of it is gone once an item closes it
    ImGui::OpenPopup("bg_menu");
  }
}

void CanvasMenus::open_line_menu(const Planned& line) {
  links_ = Lines::links_of(line);
  line_key_ = line.key;
  ImGui::OpenPopup("link_menu");
}

void CanvasMenus::draw(Frame& f, Lines& lines) {
  if (ImGui::BeginPopup("link_menu")) {
    if (!links_.empty()) draw_line_menu(f);
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("node_menu")) {
    draw_block_menu(f);
    ImGui::EndPopup();
  }
  if (ImGui::BeginPopup("bg_menu")) {
    draw_empty_menu(f, lines);
    ImGui::EndPopup();
  }
}

// --- a line: remove one link of it, or all of them ------------------------------------------------

void CanvasMenus::draw_line_menu(const Frame& f) {
  const auto& first = links_.front();
  ImGui::TextDisabled("%s → %s · %s", first.src_block.c_str(), first.dst_block.c_str(), first.kind.c_str());
  ImGui::Separator();
  if (f.locked) {  // what the line carries, nothing to change
    for (std::size_t i = 0; i < std::min(links_.size(), kShownLinks); ++i) ImGui::TextUnformatted(link_label(links_[i]).c_str());
    locked_hint(s_);
    return;
  }
  if (bends_.points.contains(line_key_) && item(Icon::Undo, tr("Straighten the line"))) {
    bends_.straighten(line_key_);
    bends_.changed();
    bends_.save();
  }
  if (first.kind == "handed") {
    hint(Icon::Library, tr("A block of the library works with it: its card says so, no link stands there to be removed"));
  } else if (s_.designing()) {
    hint(Icon::Sketch, tr("Design mode: only the sketch changes"));
  } else {
    danger([&] { draw_remove_links(); });
  }
}

void CanvasMenus::draw_remove_links() {
  if (links_.size() == 1) {
    if (item(Icon::Close, tr("Remove the link"))) edits_.unlink(links_);
    return;
  }
  for (std::size_t i = 0; i < std::min(links_.size(), kShownLinks); ++i) {
    const std::string text = fmt::format(fmt::runtime(tr("Remove {}")), link_label(links_[i])) + "##" + std::to_string(i);
    if (item(Icon::Close, text.c_str())) edits_.unlink({links_[i]});
  }
  ImGui::Separator();
  if (item(Icon::Close, fmt::format(fmt::runtime(tr("Remove all {} links")), links_.size()).c_str())) edits_.unlink(links_);
}

// --- a block, a note or a topic ------------------------------------------------------------------

void CanvasMenus::draw_block_menu(Frame& f) {
  const std::string& id = s_.dialog.target;
  const auto* b = f.snap.block(id);
  ImGui::TextDisabled("%s", s_.notes ? book_.title(f.m, id).c_str() : id.c_str());
  ImGui::Separator();
  const bool group = b != nullptr && b->kind == "group";
  const auto* box = f.m.box(id);
  auto open_item = [&] {
    if ((group || (box != nullptr && !box->closed)) && item(Icon::Layers, tr("Open"))) f.go_into = id;
    if (group && !s_.notes && item(Icon::Windows, tr("Open as a project"))) s_.open_alone(id);
  };
  if (!s_.notes) open_item();
  if (!s_.is_picked(id) && item(Icon::CheckCircle, tr("Add to the selection"))) s_.pick(id);
  if (s_.notes) open_item();
  if (s_.notes) {
    note_items(f, b);
  } else if (f.locked) {
    locked_items(f, b);
  } else {
    block_items(f, b);
  }
}

void CanvasMenus::note_items(Frame& f, const analysis::BlockRow* b) {
  const std::string& id = s_.dialog.target;
  const bool topic = b != nullptr && b->kind == "group";
  if (!topic && b != nullptr && (f.locked ? item(Icon::Eye, tr("Open the text")) : item(Icon::Pencil, tr("Edit the text")))) {
    s_.select(id);
    book_.open(f.m, id);
  }
  if (f.locked) {
    open_folder_item(b);
    locked_hint(s_);
    return;
  }
  if (b != nullptr && item(Icon::Card, tr("Rename..."))) {
    s_.note_dialog.open = "retitle";
    s_.note_dialog.target = id;
    s_.note_dialog.title = b->purpose;
    s_.note_dialog.focus = true;
  }
  if (topic && item(Icon::Plus, tr("New note in this topic..."))) new_note("add_note", id);
  if (item(Icon::Fit, tr("Reset size"))) f.reset_one = true;
  open_folder_item(b);
  ImGui::Separator();
  danger([&] {
    if (!item(Icon::Trash, tr("Remove..."))) return;
    s_.note_dialog.open = "remove";
    s_.note_dialog.target = id;
  });
}

void CanvasMenus::locked_items(Frame& f, const analysis::BlockRow* b) {
  (void)f;
  if (b != nullptr && item(Icon::Card, tr("Open card in editor"))) s_.open_file(b->dir + "/block.ksl");
  open_folder_item(b);
  if (!s_.only_looks()) {  // no schema changes
    ai_item(b);
    pin_item(b);
    own_item(b);
    zip_item(b);
  }
  locked_hint(s_);
}

void CanvasMenus::block_items(Frame& f, const analysis::BlockRow* b) {
  const bool design = s_.designing();  // only the sketch changes: the edits of the schema itself wait until it is left
  const bool leaf = b != nullptr && b->kind != "group";
  ImGui::BeginDisabled(design);
  if (leaf && item(Icon::Plus, tr("Add port..."))) s_.dialog.open = "add_port";
  if (item(Icon::Card, tr("Rename..."))) s_.dialog.open = "rename";
  if (leaf && item(Icon::Changes, tr("Split..."))) s_.dialog.open = "split";
  if (leaf && item(Icon::Link, tr("Merge into..."))) s_.dialog.open = "merge";
  ImGui::EndDisabled();
  if (item(Icon::Fit, tr("Reset size"))) f.reset_one = true;
  ImGui::Separator();
  if (b != nullptr && item(Icon::Card, tr("Open card in editor"))) s_.open_file(b->dir + "/block.ksl");
  open_folder_item(b);
  ImGui::Separator();
  ai_item(b);
  pin_item(b);
  own_item(b);
  zip_item(b);
  ImGui::Separator();
  if (design) {
    hint(Icon::Sketch, tr("Design mode: only the sketch changes"));
    return;
  }
  danger([&] {
    if (item(Icon::Close, tr("Remove"))) edits_.remove_block(s_.dialog.target);
  });
}

// Which AI works on the block (docs/adr/0131); the list stands at the top of the schema.
void CanvasMenus::ai_item(const analysis::BlockRow* b) {
  if (b == nullptr || !item(Icon::Agent, tr("AI of the block..."))) return;
  s_.select(b->id);
  s_.ask.block_ai = true;
}

// A standing instruction for the agents of the block (docs/adr/0059); the inspector's PINNED does the same.
void CanvasMenus::pin_item(const analysis::BlockRow* b) {
  if (b == nullptr || !item(Icon::Pin, tr("Pin an instruction..."))) return;
  s_.dialog.pin_group = b->kind == "group";
  s_.dialog.open = "pin";
}

// A copy of the block among the person's own blocks, from where any project takes it and the library of all gets it (docs/adr/0113).
void CanvasMenus::own_item(const analysis::BlockRow* b) {
  if (b == nullptr || b->kind != "leaf" || !item(Icon::Library, tr("Add to my blocks"))) return;
  s_.worker.pack_block(b->id);
  s_.open_library();
}

void CanvasMenus::zip_item(const analysis::BlockRow* b) {
  if (b != nullptr && item(Icon::Archive, tr("Export to zip..."))) s_.ask.zip = b->id;
}

void CanvasMenus::open_folder_item(const analysis::BlockRow* b) {
  if (b != nullptr && item(Icon::Folder, tr("Open folder"))) s_.worker.open_block_folder(b->id);
}

// --- the empty place -----------------------------------------------------------------------------

void CanvasMenus::draw_empty_menu(Frame& f, Lines& lines) {
  if (!f.locked) add_items(f);
  if (item(Icon::Fit, tr("Fit to view"))) s_.ask.fit_frames = 1;
  if (!f.locked && !f.nested && item(Icon::Arrange, tr("Arrange blocks and lines"))) s_.ask.arrange = true;
  square_lines_item();
  if (!f.locked) {
    if (item(Icon::Schema, tr("Auto layout (reset positions and sizes)"))) f.auto_layout = true;
    if (lines.any_bent() && item(Icon::Undo, tr("Straighten every line of this level"))) lines.straighten_all();
  }
  if (item(Icon::Folder, tr("Show project folder"))) s_.worker.open_folder("");
  ImGui::Separator();
  if (s_.only_looks()) {
    hint(Icon::Lock, tr("Only to look at"));
  } else if (f.locked) {
    if (item(Icon::Unlock, tr("Free the schema"))) canvas_.set_locked(false);
  } else if (item(Icon::Lock, tr("Lock the schema"))) {
    canvas_.set_locked(true);
  }
}

void CanvasMenus::add_items(const Frame& f) {
  if (design_.here()) {  // design mode: the block is the sketch's, where the menu was opened
    if (item(Icon::Sketch, tr("Add block..."))) layer_.new_block(empty_at_);
  } else if (s_.notes) {
    if (item(Icon::Plus, tr("New note..."))) new_note("add_note", f.scope);
    if (item(Icon::Folder, tr("New topic..."))) new_note("add_topic", f.scope);
  } else if (item(Icon::Plus, tr("Add block..."))) {
    design_.add_block_here();
  }
}

void CanvasMenus::new_note(const char* dialog, const std::string& topic) {
  s_.note_dialog.open = dialog;
  s_.note_dialog.target = topic;
  s_.note_dialog.title.clear();
  s_.note_dialog.focus = true;
}

void CanvasMenus::square_lines_item() {
  const bool on = s_.settings.square_lines;
  if (ImGui::MenuItem(with_icon(Icon::Corner, tr("Lines with right angles")).c_str(), nullptr, on)) canvas_.square_lines(!on);
}

}  // namespace kk::gui
