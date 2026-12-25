#include "kk/gui/keys.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <array>
#include <utility>

namespace kk::gui::keys {

namespace {

constexpr ImGuiKeyChord ctrl(ImGuiKey k) { return static_cast<ImGuiKeyChord>(ImGuiMod_Ctrl) | k; }
constexpr ImGuiKeyChord shift(ImGuiKey k) { return static_cast<ImGuiKeyChord>(ImGuiMod_Shift) | k; }
constexpr ImGuiKeyChord alt(ImGuiKey k) { return static_cast<ImGuiKeyChord>(ImGuiMod_Alt) | k; }
constexpr ImGuiKeyChord ctrl_shift(ImGuiKey k) { return static_cast<ImGuiKeyChord>(ImGuiMod_Shift) | ctrl(k); }

constexpr auto kCount = static_cast<std::size_t>(Action::Count);

// In the order of Action.
constexpr std::array<Info, kCount> kAll = {{
    {Action::FindAnything, "find", "Find anything", Icon::Search, Group::Program, ctrl(ImGuiKey_K)},
    {Action::NewProject, "new", "New project", Icon::Plus, Group::Program, ctrl(ImGuiKey_N)},
    {Action::OpenFolder, "open", "Open folder", Icon::FolderOpen, Group::Program, ctrl(ImGuiKey_O)},
    {Action::StartPage, "start", "Start page", Icon::Home, Group::Program, 0},
    {Action::NextProject, "next_project", "Next project", Icon::ChevronRight, Group::Program, ctrl(ImGuiKey_PageDown)},
    {Action::PreviousProject, "previous_project", "Previous project", Icon::ArrowLeft, Group::Program, ctrl(ImGuiKey_PageUp)},
    {Action::CloseProject, "close_project", "Close the project", Icon::Close, Group::Program, ctrl_shift(ImGuiKey_W)},
    {Action::Settings, "settings", "Settings", Icon::Gear, Group::Program, ctrl(ImGuiKey_Comma)},
    {Action::Reference, "guide", "Reference", Icon::Book, Group::Program, 0},
    {Action::SaveNote, "save", "Save the note", Icon::Check, Group::Program, ctrl(ImGuiKey_S)},

    {Action::Add, "add", "Add a block", Icon::Plus, Group::Schema, 0},
    {Action::Sketch, "sketch", "Design mode", Icon::Sketch, Group::Schema, 0},
    {Action::Arrange, "arrange", "Arrange the blocks", Icon::Arrange, Group::Schema, 0},
    {Action::Levels, "levels", "All levels", Icon::Layers, Group::Schema, 0},
    {Action::Undo, "undo", "Undo the last edit", Icon::Undo, Group::Schema, 0},
    {Action::Fit, "fit", "Fit to view", Icon::Fit, Group::Schema, 0},
    {Action::Up, "up", "Up one level", Icon::ArrowUp, Group::Schema, alt(ImGuiKey_UpArrow)},
    {Action::SchemaOnly, "only", "Schema only", Icon::Focus, Group::Schema, ImGuiKey_F11},
    {Action::Lock, "lock", "Lock the schema", Icon::Lock, Group::Schema, ctrl(ImGuiKey_L)},

    {Action::Explorer, "explorer", "Explorer", Icon::Files, Group::Panels, 0},
    {Action::Search, "search", "Search", Icon::Search, Group::Panels, ctrl_shift(ImGuiKey_F)},
    {Action::Changes, "changes", "Schema changes", Icon::Changes, Group::Panels, 0},
    {Action::Library, "library", "Library", Icon::Library, Group::Panels, ctrl_shift(ImGuiKey_X)},
    {Action::Chat, "chat", "Chat", Icon::Chat, Group::Panels, ctrl_shift(ImGuiKey_O)},
    {Action::Inspector, "inspector", "Inspector", Icon::PanelRight, Group::Panels, 0},
    {Action::Bottom, "bottom", "Bottom panel", Icon::PanelBottom, Group::Panels, 0},
    {Action::Terminal, "terminal", "Terminal", Icon::Terminal, Group::Panels, ctrl(ImGuiKey_GraveAccent)},

    {Action::Run, "run", "Build and run", Icon::Play, Group::Run, ImGuiKey_F5},
    {Action::RunOnly, "run_only", "Run without building", Icon::Play, Group::Run, ctrl(ImGuiKey_F5)},
    {Action::Stop, "stop", "Stop", Icon::Stop, Group::Run, shift(ImGuiKey_F5)},
    {Action::Tests, "tests", "Run the tests", Icon::Flask, Group::Run, 0},
    {Action::Check, "check", "Compare the schema with the code", Icon::CheckCircle, Group::Run, 0},
    {Action::Tickets, "tickets", "Run the ready tickets", Icon::Ticket, Group::Run, 0},
    {Action::Live, "live", "Agents step by step", Icon::Agent, Group::Run, 0},
}};

std::array<ImGuiKeyChord, kCount> first_keys() {
  std::array<ImGuiKeyChord, kCount> out{};
  for (std::size_t i = 0; i < kCount; ++i) out[i] = kAll[i].first;
  return out;
}

std::array<ImGuiKeyChord, kCount> g_keys = first_keys();
bool g_writing = false;
bool g_nav_off = false;
int g_listened = -10;  // the last frame in which keys were being chosen
int g_terminal = -10;  // the last frame in which the terminal had the keyboard

std::size_t at(Action a) { return static_cast<std::size_t>(a); }
ImGuiKey key_of(ImGuiKeyChord c) { return static_cast<ImGuiKey>(c & ~ImGuiMod_Mask_); }
int mods_of(ImGuiKeyChord c) { return c & ImGuiMod_Mask_; }

bool is_function_key(ImGuiKey k) { return k >= ImGuiKey_F1 && k <= ImGuiKey_F24; }

// Does a text field do something of its own with it?
bool writes(ImGuiKeyChord c) {
  if (is_function_key(key_of(c))) return false;
  const int mods = mods_of(c);
  if ((mods & ~ImGuiMod_Shift) == 0) return true;
  return (mods & ImGuiMod_Ctrl) != 0 && (key_of(c) == ImGuiKey_Z || key_of(c) == ImGuiKey_Y);
}

// The words of ImGui are kept in the file; people read a comma as ",".
std::string words(ImGuiKeyChord c, bool shown) {
  if (key_of(c) == ImGuiKey_None) return "";
  std::string out;
  for (const auto& [mod, name] : {std::pair{ImGuiMod_Ctrl, "Ctrl+"}, std::pair{ImGuiMod_Shift, "Shift+"}, std::pair{ImGuiMod_Alt, "Alt+"}, std::pair{ImGuiMod_Super, "Super+"}}) {
    if ((c & mod) != 0) out += name;
  }
  if (shown) {
    for (const auto& [key, name] : {std::pair{ImGuiKey_Comma, ","}, std::pair{ImGuiKey_Period, "."}, std::pair{ImGuiKey_Slash, "/"}, std::pair{ImGuiKey_Semicolon, ";"},
                                    std::pair{ImGuiKey_Apostrophe, "'"}, std::pair{ImGuiKey_LeftBracket, "["}, std::pair{ImGuiKey_RightBracket, "]"},
                                    std::pair{ImGuiKey_Backslash, "\\"}, std::pair{ImGuiKey_GraveAccent, "`"}, std::pair{ImGuiKey_Minus, "-"}, std::pair{ImGuiKey_Equal, "="},
                                    std::pair{ImGuiKey_UpArrow, "Up"}, std::pair{ImGuiKey_DownArrow, "Down"}, std::pair{ImGuiKey_LeftArrow, "Left"},
                                    std::pair{ImGuiKey_RightArrow, "Right"}}) {
      if (key_of(c) == key) return out + name;
    }
  }
  return out + ImGui::GetKeyName(key_of(c));
}

bool can_be_chosen(ImGuiKey k) {
  if (k >= ImGuiKey_LeftCtrl && k <= ImGuiKey_RightSuper) return false;
  return k != ImGuiKey_CapsLock && k != ImGuiKey_ScrollLock && k != ImGuiKey_NumLock;
}

std::optional<ImGuiKeyChord> read(std::string_view s) {
  if (s.empty()) return 0;
  ImGuiKeyChord out = 0;
  for (const auto& [mod, name] : {std::pair{ImGuiMod_Ctrl, std::string_view("Ctrl+")}, std::pair{ImGuiMod_Shift, std::string_view("Shift+")},
                                  std::pair{ImGuiMod_Alt, std::string_view("Alt+")}, std::pair{ImGuiMod_Super, std::string_view("Super+")}}) {
    if (s.starts_with(name)) {
      out |= mod;
      s.remove_prefix(name.size());
    }
  }
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; ++k) {
    if (can_be_chosen(static_cast<ImGuiKey>(k)) && s == ImGui::GetKeyName(static_cast<ImGuiKey>(k))) return out | k;
  }
  return std::nullopt;
}

}  // namespace

std::span<const Info> all() { return kAll; }
const Info& info(Action a) { return kAll[at(a)]; }
std::optional<Action> find(std::string_view id) {
  for (const auto& i : kAll) {
    if (id == i.id) return i.action;
  }
  return std::nullopt;
}

ImGuiKeyChord of(Action a) { return g_keys[at(a)]; }

std::optional<Action> set(Action a, ImGuiKeyChord chord) {
  std::optional<Action> lost;
  if (chord != 0) {
    for (std::size_t i = 0; i < kCount; ++i) {
      if (i == at(a) || g_keys[i] != chord) continue;
      g_keys[i] = 0;
      lost = kAll[i].action;
    }
  }
  g_keys[at(a)] = chord;
  return lost;
}

bool reserved(ImGuiKeyChord chord) {
  const ImGuiKey k = key_of(chord);
  const int mods = mods_of(chord);
  if (k == ImGuiKey_Tab || k == ImGuiKey_Escape) return true;  // the next field, the next window; close
  if ((mods & ~ImGuiMod_Shift) == 0) {
    // Moves in a text and in lists; F shows the chosen block on the schema.
    for (auto r : {ImGuiKey_Enter, ImGuiKey_KeypadEnter, ImGuiKey_Space, ImGuiKey_Backspace, ImGuiKey_Delete, ImGuiKey_LeftArrow, ImGuiKey_RightArrow,
                   ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Home, ImGuiKey_End, ImGuiKey_PageUp, ImGuiKey_PageDown, ImGuiKey_F}) {
      if (k == r) return true;
    }
  }
  if (mods == ImGuiMod_Ctrl) {
    for (auto r : {ImGuiKey_A, ImGuiKey_C, ImGuiKey_V, ImGuiKey_X, ImGuiKey_Enter, ImGuiKey_KeypadEnter}) {
      if (k == r) return true;
    }
  }
  return false;
}

bool pressed(Action a) {
  const ImGuiKeyChord c = of(a);
  if (c == 0 || listening() || !ImGui::IsKeyChordPressed(c)) return false;
  // The shell's keys (Ctrl+R, Ctrl+K, F5, F10 of htop...): only Ctrl+Shift chords and the terminal's own key pass.
  if (terminal_keys() && a != Action::Terminal && ((c & ImGuiMod_Ctrl) == 0 || (c & ImGuiMod_Shift) == 0)) return false;
  if (!writes(c)) return true;
  return !g_writing && !ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

void end_frame() {
  auto& io = ImGui::GetIO();
  g_writing = io.WantTextInput;
  const bool keys_taken = listening() || terminal_keys();
  if (keys_taken && (io.ConfigFlags & ImGuiConfigFlags_NavEnableKeyboard) != 0) {
    io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;
    g_nav_off = true;
  } else if (!keys_taken && std::exchange(g_nav_off, false)) {
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  }
}

void listen() { g_listened = ImGui::GetFrameCount(); }
void terminal_has_keys() { g_terminal = ImGui::GetFrameCount(); }
bool terminal_keys() { return ImGui::GetFrameCount() - g_terminal <= 1; }
bool listening() { return ImGui::GetFrameCount() - g_listened <= 1; }

ImGuiKeyChord pressed_now() {
  for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_GamepadStart; ++k) {
    const auto key = static_cast<ImGuiKey>(k);
    if (can_be_chosen(key) && ImGui::IsKeyPressed(key, false)) return static_cast<ImGuiKeyChord>(ImGui::GetIO().KeyMods) | k;
  }
  return 0;
}

std::string text(ImGuiKeyChord chord) { return words(chord, true); }

std::map<std::string, std::string> changes() {
  std::map<std::string, std::string> out;
  for (std::size_t i = 0; i < kCount; ++i) {
    if (g_keys[i] != kAll[i].first) out[kAll[i].id] = words(g_keys[i], false);
  }
  return out;
}

void load(const std::map<std::string, std::string>& changed) {
  g_keys = first_keys();
  // First what was taken away: the keys one action lost may be those another one has now.
  for (const auto& [id, keys] : changed) {
    if (auto a = find(id); a && read(keys)) g_keys[at(*a)] = 0;
  }
  for (const auto& [id, keys] : changed) {
    auto a = find(id);
    auto c = read(keys);
    if (a && c && *c != 0 && !reserved(*c)) (void)set(*a, *c);
  }
}

}  // namespace kk::gui::keys
