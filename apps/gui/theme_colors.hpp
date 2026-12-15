#pragma once
#include <imgui.h>

namespace kk::gui::theme {

// Palette (docs/adr/0071): blue-grey surfaces of one hue, each step a little lighter, and quiet signal colors.
// Chosen in OKLCH and held by tests/palette_test.cpp: the darkest surface is no darker than L 0.24, text on
// any surface has a contrast of 7 to 12 (more glares on a dark screen, less is hard to read), quiet text at
// least 4.5, no color has a chroma over 0.13.
inline constexpr ImU32 kEditorBg = IM_COL32(30, 34, 41, 255);      // #1E2229 schema and code
inline constexpr ImU32 kHeaderBg = IM_COL32(33, 38, 45, 255);      // #21262D the header with the search
inline constexpr ImU32 kMenuBg = kHeaderBg;                        // menu bar
inline constexpr ImU32 kActivityBg = kHeaderBg;                    // the icon rail
inline constexpr ImU32 kStatusBg = kHeaderBg;                      // status bar
inline constexpr ImU32 kSideBg = IM_COL32(36, 42, 50, 255);        // #242A32 panels
inline constexpr ImU32 kTitleBg = IM_COL32(40, 46, 54, 255);       // #282E36 title rows of the panels
inline constexpr ImU32 kCardBg = IM_COL32(45, 52, 61, 255);        // #2D343D cards, blocks, popups
inline constexpr ImU32 kCardHead = IM_COL32(52, 60, 71, 255);      // #343C47 title rows of cards and frames, buttons
inline constexpr ImU32 kInputBg = kEditorBg;                       // text fields
inline constexpr ImU32 kBorder = IM_COL32(52, 59, 68, 255);        // #343B44
inline constexpr ImU32 kBorderStrong = IM_COL32(77, 86, 98, 255);  // #4D5662
inline constexpr ImU32 kHover = IM_COL32(48, 55, 65, 255);         // #303741
inline constexpr ImU32 kSelected = IM_COL32(42, 61, 82, 255);      // #2A3D52
inline constexpr ImU32 kText = IM_COL32(208, 214, 223, 255);       // #D0D6DF
inline constexpr ImU32 kTextMuted = IM_COL32(152, 161, 173, 255);  // #98A1AD
inline constexpr ImU32 kTextFaint = IM_COL32(112, 122, 135, 255);  // #707A87 line numbers, what is off
inline constexpr ImU32 kAccent = IM_COL32(59, 113, 183, 255);      // #3B71B7 main buttons (white text on it: 5:1)
inline constexpr ImU32 kAccentSoft = IM_COL32(117, 184, 230, 255); // #75B8E6 what is chosen, focus, links
inline constexpr ImU32 kGreen = IM_COL32(119, 192, 139, 255);      // #77C08B good
inline constexpr ImU32 kOrange = IM_COL32(223, 174, 104, 255);     // #DFAE68 waiting, a warning
inline constexpr ImU32 kYellow = IM_COL32(224, 197, 121, 255);     // #E0C579 agents at work, kept
inline constexpr ImU32 kRed = IM_COL32(227, 126, 124, 255);        // #E37E7C wrong
inline constexpr ImU32 kPurple = IM_COL32(188, 153, 214, 255);     // #BC99D6 drift, shared, the prototype
inline constexpr ImU32 kTeal = IM_COL32(106, 193, 187, 255);       // #6AC1BB implemented

}  // namespace kk::gui::theme
