#pragma once
// What the two ways to draw Markdown share: markdown_view.cpp, markdown_text.cpp.
#include <imgui.h>

namespace kk::gui {

ImU32 code_ground();                                             // behind code in a sentence
void task_box(ImDrawList* dl, ImVec2 a, float size, bool done);  // of a task item, `a` its upper left corner

}  // namespace kk::gui
