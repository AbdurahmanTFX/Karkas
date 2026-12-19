#pragma once
// Motion of karkas-gui (docs/adr/0071): values that glide to their target, and popups, dialogs and panels that
// fade in and out. Frames are drawn only while something moves (running()), so an idle window stays idle (14.8).
#include <imgui.h>

namespace kk::gui::anim {

// Once per frame, right after ImGui::NewFrame(). `on` = false: every value is at its target at once
// (Settings: "Smooth animations").
void begin_frame(bool on);
// Something has not arrived yet: the next frame must be drawn without waiting for an event.
[[nodiscard]] bool running();

// The value kept for `id`, moved toward `target` (about `seconds` to arrive). The first time it starts at
// `from` (the target itself when omitted: nothing moves when a thing is first shown).
float to(ImGuiID id, float target, float seconds = 0.16f);
float to(ImGuiID id, float target, float seconds, float from);
// The same for a thing that is on or off: 0..1.
inline float on(ImGuiID id, bool v, float seconds = 0.14f) { return to(id, v ? 1.0f : 0.0f, seconds, v ? 1.0f : 0.0f); }
// 0..1 since the value `key` of `id` last changed (a page turned, a level entered): 1 = arrived.
float since_change(ImGuiID id, ImGuiID key, float seconds = 0.2f);

// The eased course of a move: fast at the start, soft at the end.
inline float ease_out(float t) { return 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); }

// Steps of something that goes on while there is work: a rest, one step, a rest... `t` in seconds since it
// began; 2.5 = halfway through the third step. Soft at both ends of a step.
[[nodiscard]] float steps(double t, float step_seconds, float rest_seconds);
// What is drawn by the clock and not by a value above moves now: the next frame without waiting for an event.
void keep_moving();
[[nodiscard]] bool enabled();  // "Smooth animations" of the settings

// After ImGui::Render(), before its data is drawn: windows that just appeared fade in (popups and dialogs
// slide a little), popups that just closed fade out.
void windows();
// Frees what windows() keeps between frames; before the ImGui context goes.
void shutdown();

}  // namespace kk::gui::anim
