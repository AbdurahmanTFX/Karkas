#pragma once
// The keys of karkas-gui (docs/adr/0071): what can be done by a key, the keys it has, and those the human chose in
// Settings → Keys. The interface names no keys anywhere else.
#include <imgui.h>

#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "kk/gui/icons.hpp"

namespace kk::gui::keys {

enum class Action {
  // the program
  FindAnything, NewProject, OpenFolder, StartPage, NextProject, PreviousProject, CloseProject, Settings, Reference, SaveNote,
  // the schema
  Add, Sketch, Arrange, Levels, Undo, Fit, Up, SchemaOnly, Lock,
  // the panels
  Explorer, Search, Changes, Library, Chat, Inspector, Bottom, Terminal,
  // build, run, agents
  Run, RunOnly, Stop, Tests, Check, Tickets, Live,
  Count
};
enum class Group { Program, Schema, Panels, Run, Count };

struct Info {
  Action action;
  const char* id;    // in gui.json
  const char* name;  // in the settings, translated there
  Icon icon;
  Group group;
  ImGuiKeyChord first;  // what it has until the human chooses, 0 = none
};
std::span<const Info> all();
const Info& info(Action a);
std::optional<Action> find(std::string_view id);

[[nodiscard]] ImGuiKeyChord of(Action a);  // 0 = none
// Gives the keys to `a`; who had them before has none now and is returned.
std::optional<Action> set(Action a, ImGuiKeyChord chord);
// Keys of the text fields and of the schema itself (Enter, Esc, Ctrl+C...): not for a command.
[[nodiscard]] bool reserved(ImGuiKeyChord chord);

// The keys of `a` were pressed in this frame. Keys that also write text (a letter, Ctrl+Z) do nothing while a text
// is being written or a menu is open; nothing does while keys are being chosen.
[[nodiscard]] bool pressed(Action a);
// At the end of a frame: remembers whether a text field has the keyboard (some say so only while they are drawn),
// and keeps the arrows, Enter, Esc and Alt from moving through the window while keys are being chosen.
void end_frame();
// The terminal has the keyboard (docs/adr/0077): said in every frame while it lasts. Its keys are the shell's then:
// only chords with Ctrl+Shift stay commands, and the arrows, Tab and Esc do not move through the window.
void terminal_has_keys();
[[nodiscard]] bool terminal_keys();
// Keys are being chosen: said in every frame while it lasts.
void listen();
[[nodiscard]] bool listening();
// What was pressed just now, with Ctrl, Shift, Alt; 0 = nothing, or only those.
[[nodiscard]] ImGuiKeyChord pressed_now();

// "Ctrl+Shift+O", as it is shown; "" for none.
std::string text(ImGuiKeyChord chord);

// What differs from the first keys: action id → keys in ImGui's words ("Ctrl+Comma"), "" = none.
std::map<std::string, std::string> changes();
void load(const std::map<std::string, std::string>& changed);

}  // namespace kk::gui::keys
