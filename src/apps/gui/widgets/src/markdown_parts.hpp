#pragma once
// What the two ways to draw Markdown share: markdown_view.cpp, markdown_text.cpp.
#include <imgui.h>

#include <vector>

namespace kk::gui {

ImU32 code_ground();                                             // behind code in a sentence
void task_box(ImDrawList* dl, ImVec2 a, float size, bool done);  // of a task item, `a` its upper left corner

// How wide words are: on one line, and the longest of them.
struct Widths {
  float line = 0, word = 0;
};
// The widths of a table's columns in the room `w`: each on one line, else its longest word and a share of the rest, else all shrunk to the
// room there is, none under `least`.
std::vector<float> column_widths(const std::vector<Widths>& columns, float w, float least);

}  // namespace kk::gui
