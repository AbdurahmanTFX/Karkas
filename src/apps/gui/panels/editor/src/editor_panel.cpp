#include "kk/gui/editor_panel.hpp"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <TextEditor.h>  // after <cstdint>, which it needs

#include "kk/base/markdown.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/text.hpp"
#include "kk/gui/canvas.hpp"
#include "kk/gui/chat_panel.hpp"
#include "kk/gui/drop.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/gui/icons.hpp"
#include "kk/gui/ksl_lang.hpp"
#include "kk/gui/library_panel.hpp"
#include "kk/gui/markdown_lang.hpp"
#include "kk/gui/markdown_view.hpp"
#include "kk/gui/note_book.hpp"
#include "kk/gui/state.hpp"
#include "kk/gui/task_panel.hpp"
#include "kk/gui/theme.hpp"
#include "kk/gui/theme_colors.hpp"
#include "kk/gui/toolbar.hpp"
#include "kk/gui/widgets.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

namespace {

constexpr double kAutosaveAfter = 1.5;  // seconds without typing

std::string editor_text(const TextEditor& ed) {
  auto text = ed.GetText();
  if (text.ends_with('\n')) text.pop_back();
  return text;
}

}  // namespace

EditorPanel::EditorPanel(State& s, NoteBook& book, Canvas& canvas, Toolbar& toolbar, ChatPanel& chat, TaskPanel& task, LibraryPanel& library)
    : s_(s), book_(book), canvas_(canvas), toolbar_(toolbar), chat_(chat), task_(task), library_(library) {}

EditorPanel::~EditorPanel() {
  // Notes typed but not saved yet (the pause before the autosave had not passed): written now, here —
  // the worker may stop before it would take a job (ADR 0038).
  for (const auto& [file, at] : note_edited_at_) {
    (void)at;
    if (auto it = editors_.find(file); it != editors_.end() && it->second) (void)base::write_file(s_.root / file, editor_text(*it->second));
  }
}

bool EditorPanel::begin_window() {
  ImGui::SetNextWindowPos(s_.room.work.min, ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(s_.room.work.w(), s_.room.work.h()), ImGuiCond_Always);
  ImGui::SetNextWindowViewport(ImGui::GetMainViewport()->ID);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::col(theme::kEditorBg));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoSavedSettings |
                        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse;
  bool open = ImGui::Begin("Editor###editor", nullptr, fl);
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor();
  return open;
}

// --- editor -----------------------------------------------------------------------------------

void EditorPanel::draw(const Model& m) {
  if (!begin_window()) {
    ImGui::End();
    return;
  }
  if (!s_.ask.editor_tab.empty()) s_.shown.tab = s_.ask.editor_tab;
  const bool library = s_.shown.library && s_.shown.tab == kLibraryTab;
  if (!library && std::find(s_.shown.files.begin(), s_.shown.files.end(), s_.shown.tab) == s_.shown.files.end()) s_.shown.tab = kSchemaTab;
  s_.req.shop = s_.library_shown();
  // What the tab shows comes first, under the tab bar: the schema over the whole work area
  // (the panels lie on it), a file in the part no panel covers.
  ImVec2 body_min(s_.room.free.min.x, s_.room.free.min.y + s_.room.chrome_h);
  ImVec2 body_size(std::max(1.0f, s_.room.free.w()), std::max(1.0f, s_.room.free.h() - s_.room.chrome_h));
  if (s_.shown.tab == kSchemaTab) {
    // An empty level explains itself, unless a prototype is drawn on it or a block was let go there.
    if (!s_.design && s_.lit.dropped.change.empty() && (m.snap->blocks.empty() || (m.graph.nodes.empty() && m.req.scope == s_.req.scope))) {
      ImGui::SetCursorScreenPos(body_min);
      ImGui::BeginChild("##empty", body_size, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
      const auto* carried = ImGui::GetDragDropPayload();  // a block of the library needs a place to be let go at
      if (s_.conversation(&m) && (carried == nullptr || !carried->IsDataType(kLibraryDrag))) {  // a project without blocks starts as a conversation (ADR 0071)
        if (!std::exchange(chat_greeted_, true)) s_.ask.chat_box = true;
        if (s_.tool) task_.draw(m, true);
        else chat_.draw(&m, true);
      } else {
        canvas_.draw_empty(m);
      }
      ImGui::EndChild();
    } else {
      ImGui::SetCursorScreenPos(s_.room.work.min);
      canvas_.draw(m);
    }
  } else {
    ImGui::SetCursorScreenPos(body_min);
    ImGui::BeginChild(library ? "##library" : "##file", body_size, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (library) library_.draw_page(m);
    else file_body(m, s_.shown.tab);
    ImGui::EndChild();
  }
  const bool several = s_.shown.library || !s_.shown.files.empty();
  if (s_.conversation(&m) && !several) {  // nothing to choose from and nothing to edit yet
    s_.room.chrome_h = 0;
    s_.ask.editor_tab.clear();
    ImGui::End();
    return;
  }
  // The tab bar and the toolbar of the tab, over the schema.
  ImGui::SetCursorScreenPos(s_.room.free.min);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::BeginChild("##chrome", ImVec2(std::max(1.0f, s_.room.free.w()), 0), ImGuiChildFlags_AutoResizeY,
                    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleColor();
  auto toolbar = [&] {
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + 8, ImGui::GetCursorPosY() + 6));
    ImGui::BeginGroup();
    toolbar_.draw(m);
    ImGui::EndGroup();
    ImGui::Dummy(ImVec2(1, 2));
  };
  if (!several) toolbar();  // one thing to show: no tabs
  // Tab bar and tab items must see the same frame padding (sizes are computed per item).
  auto begin_tab = [](const std::string& label, bool* open, ImGuiTabItemFlags flags) {
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12, 6));
    bool r = ImGui::BeginTabItem(label.c_str(), open, flags);
    ImGui::PopStyleVar();
    return r;
  };
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12, 6));
  bool tabs = several && ImGui::BeginTabBar("##editor_tabs", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll);
  bool close = false;  // the library
  ImGui::PopStyleVar();
  if (tabs) {
    ImGuiTabItemFlags sf = s_.ask.editor_tab == kSchemaTab ? ImGuiTabItemFlags_SetSelected : 0;
    const bool talk = m.snap->blocks.empty() && !s_.design;  // the chat is there, and nothing a tool could be used on
    if (begin_tab((talk ? with_icon(Icon::Chat, tr("Chat")) : with_icon(Icon::Schema, tr("Schema"))) + "###tab_schema", nullptr, sf | ImGuiTabItemFlags_Leading)) {
      s_.shown.tab = kSchemaTab;
      if (!talk) toolbar();
      ImGui::EndTabItem();
    }
    if (s_.shown.library) {
      bool open = true;
      if (begin_tab(with_icon(Icon::Library, tr("Library")) + "###tab_library", &open, s_.ask.editor_tab == kLibraryTab ? ImGuiTabItemFlags_SetSelected : 0)) {
        s_.shown.tab = kLibraryTab;
        ImGui::EndTabItem();
      }
      if (!open) close = true;
    }
    auto files = s_.shown.files;
    for (const auto& f : files) {
      bool open = true;
      ImGuiTabItemFlags ff = s_.ask.editor_tab == f ? ImGuiTabItemFlags_SetSelected : 0;
      std::string label = with_icon(f.ends_with(".ksl") ? Icon::Card : Icon::Code, std::filesystem::path(f).filename().string());
      std::string note = s_.notes ? book_.id_of_file(m, f) : std::string();
      if (!note.empty()) label = with_icon(Icon::Pencil, book_.title(m, note)) + (note_dirty(f) ? " ●" : "");
      if (begin_tab(label + "###tab_" + f, &open, ff)) {
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) ImGui::SetTooltip("%s", f.c_str());
        s_.shown.tab = f;
        s_.req.open_file = f;
        file_header(m, f);
        ImGui::EndTabItem();
      }
      if (!open && note_dirty(f)) {  // a closed note keeps what was typed
        if (auto it = editors_.find(f); it != editors_.end() && it->second) {
          auto text = editor_text(*it->second);
          s_.worker.save_note(f, text);
          note_saved_text_[f] = text;
        }
        note_edited_at_.erase(f);
      }
      if (!open) {
        std::erase(s_.shown.files, f);
        editors_.erase(f);
        editor_loaded_.erase(f);
        if (s_.req.open_file == f) s_.req.open_file.clear();
        if (s_.shown.tab == f) s_.shown.tab = kSchemaTab;
      }
    }
    const auto* bar = ImGui::GetCurrentTabBar();
    ImGui::EndTabBar();
    ui::tab_line(ImGui::GetWindowDrawList(), *bar, ImGui::GetID("chosen_tab"));
  }
  ImGui::EndChild();
  s_.room.chrome_h = ImGui::GetItemRectSize().y;
  // A thin shadow under the toolbar: the schema goes on beneath it.
  auto* dl = ImGui::GetWindowDrawList();
  float y = s_.room.free.min.y + s_.room.chrome_h;
  dl->AddRectFilledMultiColor(ImVec2(s_.room.free.min.x, y), ImVec2(s_.room.free.max.x, y + 6), theme::shade(70), theme::shade(70),
                              IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
  s_.ask.editor_tab.clear();
  if (close) s_.close_library();
  ImGui::End();
}

void EditorPanel::file_header(const Model& m, const std::string& file) {
  ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + 10, ImGui::GetCursorPosY() + 4));
  if (std::string note = s_.notes ? book_.id_of_file(m, file) : std::string(); !note.empty()) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(book_.title(m, note).c_str());
    ImGui::SameLine();
    ui::muted("%s", file.c_str());
    ImGui::SameLine();
    bool dirty = note_dirty(file);
    ImGui::TextColored(dirty ? theme::col(theme::kOrange) : theme::col(theme::kGreen), "%s", dirty ? tr("● edited") : tr("saved"));
    ImGui::SameLine();
    ImGui::BeginDisabled(!dirty);
    if (ui::icon_button("note_save", Icon::Check, tr("Save"))) save_notes(true);
    ImGui::EndDisabled();
    if (base::md::is_markdown_file(file)) note_view_buttons(file);
    ImGui::Dummy(ImVec2(1, 2));
    return;
  }
  std::string crumbs = base::replace_all(file, "/", "  ›  ");
  ImGui::AlignTextToFramePadding();
  ui::muted("%s", crumbs.c_str());
  ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::GetFrameHeight() * 1.6f);
  if (ui::icon_button("ext_edit", Icon::PopOut, tr("Open in the external editor"))) {
    auto it = editors_.find(file);
    int line = it != editors_.end() && it->second ? it->second->GetCursorPosition().mLine + 1 : 1;
    s_.worker.open_in_editor(file, line);
  }
  ImGui::Dummy(ImVec2(1, 2));
}

void EditorPanel::file_body(const Model& m, const std::string& file) {
  auto& ed = editors_[file];
  const bool note = s_.notes && !book_.id_of_file(m, file).empty();  // a note's text is written here (ADR 0038)
  const bool md = note && base::md::is_markdown_file(file);      // and shown rendered (ADR 0040)
  if (!ed) {
    ed = std::make_unique<TextEditor>();
    if (md) {
      ed->SetLanguageDefinition(markdown_language());
    } else if (file.ends_with(".ksl")) {
      ed->SetLanguageDefinition(ksl_language());
    } else if (!note) {
      ed->SetLanguageDefinition(TextEditor::LanguageDefinition::CPlusPlus());
    }
    ed->SetReadOnly(!note);
    ed->SetShowWhitespaces(false);
  }
  if (auto& colored = editor_colors_[file]; colored != theme::version()) {
    colored = theme::version();
    auto pal = TextEditor::GetDarkPalette();
    auto set = [&](TextEditor::PaletteIndex i, ImU32 c) { pal[static_cast<int>(i)] = c; };
    using PI = TextEditor::PaletteIndex;
    set(PI::Default, theme::kText);
    set(PI::Keyword, theme::kAccentSoft);
    set(PI::Number, theme::mix(theme::kGreen, theme::kText, 0.4f));
    set(PI::String, theme::kOrange);
    set(PI::CharLiteral, theme::kOrange);
    set(PI::Punctuation, theme::mix(theme::kText, theme::kTextMuted, 0.5f));
    set(PI::Preprocessor, theme::kPurple);
    set(PI::PreprocIdentifier, theme::kPurple);
    set(PI::Identifier, theme::kText);
    set(PI::KnownIdentifier, theme::kTeal);
    set(PI::Comment, theme::kTextMuted);
    set(PI::MultiLineComment, theme::kTextMuted);
    set(PI::Background, theme::kEditorBg);
    set(PI::LineNumber, theme::kTextFaint);
    set(PI::Selection, theme::with_alpha(theme::kAccent, 0.35f));
    set(PI::CurrentLineFill, theme::with_alpha(theme::kLift, 0.04f));
    set(PI::CurrentLineEdge, theme::with_alpha(theme::kLift, 0.055f));
    set(PI::Cursor, theme::kText);
    if (note) pal[static_cast<int>(TextEditor::PaletteIndex::Default)] = theme::kText;  // prose, not code
    if (md) pal = markdown_palette(pal);
    ed->SetPalette(pal);
  }
  // The file as it is on disk, unless the text is being edited or a save has not reached the model yet.
  bool waiting = false;
  if (auto it = note_saved_text_.find(file); it != note_saved_text_.end()) {
    if (m.req.open_file == file && m.code_text == it->second) {
      note_saved_text_.erase(it);
    } else {
      waiting = true;
    }
  }
  if (m.req.open_file == file && editor_loaded_[file] != m.code_text && !note_dirty(file) && !waiting) {
    ed->SetText(m.code_text);
    editor_loaded_[file] = m.code_text;
    note_preview_[file].stale = true;
  }
  if (s_.ask.code_file == file && m.req.open_file == file && editor_loaded_[file] == m.code_text) {
    ed->SetCursorPosition(TextEditor::Coordinates(s_.ask.code_line - 1, 0));
    s_.ask.code_file.clear();
  }
  // A double click on the rendered text (or in the inspector) asked to edit at a line.
  if (md && s_.ask.note_file == file && m.req.open_file == file && editor_loaded_[file] == m.code_text) {
    if (note_view_of(file) == NoteView::Preview) set_note_view(file, NoteView::Split);
    ed->SetCursorPosition(TextEditor::Coordinates(std::max(0, s_.ask.note_line - 1), 0));
    s_.ask.note_keyboard = file;
    s_.ask.note_file.clear();
  }
  NoteView view = md ? note_view_of(file) : NoteView::Edit;
  if (view == NoteView::Preview && s_.ask.note_keyboard == file) view = NoteView::Split;  // a new note: type at once
  // Links of images dropped or pasted (ADR 0041): at the cursor, on lines of their own (at the end when
  // only the view is shown).
  if (auto pit = note_pending_insert_.find(file);
      md && pit != note_pending_insert_.end() && m.req.open_file == file && (editor_loaded_[file] == m.code_text || note_dirty(file))) {
    if (view == NoteView::Preview) {
      ed->MoveBottom();
      ed->MoveEnd();
    }
    std::string text = base::join(pit->second, "\n") + "\n";
    if (ed->GetCursorPosition().mColumn > 0) text = "\n" + text;
    ed->InsertText(text);
    note_edited_at_[file] = ImGui::GetTime();
    note_preview_[file].stale = true;
    note_pending_insert_.erase(pit);
  }
  // Ctrl+V with an image in the clipboard and no text: the image is saved next to the note and linked.
  if (md && note_focus_prev_ == file && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_V)) {
    const char* clip = ImGui::GetClipboardText();
    if (clip == nullptr || *clip == '\0') s_.worker.paste_image(file);
  }
  if (view == NoteView::Preview) {
    note_preview(m, file, *ed, ImVec2(0, 0));
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) note_window_focused_ = file;
    return;
  }
  const float split_w = view == NoteView::Split ? std::floor(ImGui::GetContentRegionAvail().x * 0.5f) : 0.0f;
  ImGui::PushFont(theme::mono_font());
  ed->Render("##code", ImVec2(split_w, 0));
  ImGui::PopFont();
  if (note && s_.ask.note_keyboard == file) {
    // A note just opened: type at once. The editor's own child window (the last one made in this
    // window) gets the keyboard, for a moment: the tab bar settles over a frame or two, and a window
    // not drawn in a frame loses the focus.
    if (note_focus_until_ == 0) note_focus_until_ = ImGui::GetTime() + 0.5;
    if (const auto& kids = ImGui::GetCurrentWindow()->DC.ChildWindows; !kids.empty()) ImGui::FocusWindow(kids.back());
    if (ImGui::GetTime() > note_focus_until_ || ImGui::IsMouseClicked(0)) {
      s_.ask.note_keyboard.clear();
      note_focus_until_ = 0;
    }
  }
  if (note && ed->IsTextChanged()) {
    note_edited_at_[file] = ImGui::GetTime();
    if (md) note_preview_[file].stale = true;
  }
  if (view == NoteView::Split) {
    ImGui::SameLine(0, 4);
    note_preview(m, file, *ed, ImVec2(0, 0));
  }
  if (md && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) note_window_focused_ = file;
}

bool EditorPanel::note_dirty(const std::string& file) const { return note_edited_at_.contains(file); }

void EditorPanel::save_notes(bool all) {
  double now = ImGui::GetTime();
  for (auto it = note_edited_at_.begin(); it != note_edited_at_.end();) {
    auto ed = editors_.find(it->first);
    if (ed == editors_.end() || !ed->second) {
      it = note_edited_at_.erase(it);
      continue;
    }
    if (!all && now - it->second < kAutosaveAfter) {
      ++it;
      continue;
    }
    auto text = editor_text(*ed->second);
    s_.worker.save_note(it->first, text);
    editor_loaded_[it->first] = text;
    note_saved_text_[it->first] = text;
    it = note_edited_at_.erase(it);
  }
}

// --- Markdown notes (ADR 0040) ------------------------------------------------------------------------

EditorPanel::NoteView EditorPanel::note_view_of(const std::string& file) {
  auto [it, made] = note_view_.try_emplace(file, static_cast<NoteView>(std::clamp(s_.settings.note_view, 0, 2)));
  return it->second;
}

void EditorPanel::set_note_view(const std::string& file, NoteView v) {
  note_view_[file] = v;
  if (s_.settings.note_view != static_cast<int>(v)) {
    s_.settings.note_view = static_cast<int>(v);  // the next note opens the same way
    s_.settings_changed();
  }
}

void EditorPanel::note_view_buttons(const std::string& file) {
  NoteView v = note_view_of(file);
  ImGui::SameLine(0, 14);
  if (ui::icon_button("nv_edit", Icon::Pencil, tr("The text as written (Markdown)"), v == NoteView::Edit)) {
    set_note_view(file, NoteView::Edit);
  }
  ImGui::SameLine(0, 2);
  if (ui::icon_button("nv_split", Icon::Windows, tr("Both"), v == NoteView::Split)) {
    set_note_view(file, NoteView::Split);
  }
  ImGui::SameLine(0, 2);
  if (ui::icon_button("nv_view", Icon::Eye, tr("Rendered"), v == NoteView::Preview)) {
    set_note_view(file, NoteView::Preview);
  }
}

void EditorPanel::note_preview(const Model& m, const std::string& file, TextEditor& ed, ImVec2 size) {
  auto& pv = note_preview_[file];
  if (pv.stale) {
    pv.doc = base::md::parse(editor_text(ed));
    pv.stale = false;
  }
  const float em = ImGui::GetFontSize();
  ImGui::PushStyleColor(ImGuiCol_ChildBg, theme::col(theme::kEditorBg));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(em * 1.4f, em * 0.9f));
  if (ImGui::BeginChild("##note_view", size, ImGuiChildFlags_AlwaysUseWindowPadding)) {
    // A column one can read: centered when the tab is wide.
    const float column = em * 46;
    const float avail = ImGui::GetContentRegionAvail().x;
    if (avail > column) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail - column) * 0.5f);
    if (pv.doc.empty()) {
      ui::muted("%s", tr("(empty: Text writes it)"));
    } else if (auto click = markdown_view("note_md", pv.doc, book_.link_kind(m, file), std::numeric_limits<std::size_t>::max(), column,
                                          book_.image_fn(file))) {
      if (click->dbl) {
        s_.ask.note_file = file;
        s_.ask.note_line = click->line;
      } else {
        book_.follow(m, file, *click, true);
      }
    }
    ImGui::Dummy(ImVec2(1, em * 2));
  }
  ImGui::EndChild();
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
}

void EditorPanel::begin_frame(const Model* m) {
  book_.begin_frame();
  note_focus_prev_ = std::exchange(note_window_focused_, std::string());
  if (m != nullptr) take_files(*m);
}

void EditorPanel::take_files(const Model& m) {
  // Files dropped on the window go into the Markdown note whose tab is open, else the note selected.
  if (auto dropped = take_dropped(); !dropped.empty()) {
    std::string target;
    if (s_.notes && s_.shown.tab != kSchemaTab && base::md::is_markdown_file(s_.shown.tab) && !book_.id_of_file(m, s_.shown.tab).empty()) {
      target = s_.shown.tab;
    } else if (const auto* n = s_.notes ? book_.of(m, s_.req.selected) : nullptr; n != nullptr && n->markdown) {
      target = n->file;
    }
    if (target.empty()) {
      s_.worker.say(tr("Drop files on a note"));
    } else {
      s_.worker.attach_files(target, std::move(dropped));
    }
  }
  // Links the worker made (dropped files, a pasted image): into the note's editor, its tab opened if needed.
  for (const auto& ins : m.note_inserts) {
    if (ins.id <= note_insert_seen_) continue;
    note_insert_seen_ = ins.id;
    note_pending_insert_[ins.note_file].push_back(ins.text);
    if (auto id = book_.id_of_file(m, ins.note_file); !id.empty() && s_.shown.tab != ins.note_file) book_.open(m, id);
  }
}

}  // namespace kk::gui
