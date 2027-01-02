#pragma once
// A box of uncut code from inside (docs/adr/0124): its folders as tiles, as large as the lines in them.
#include <vector>

#include "kk/gui/free_spot.hpp"
#include "kk/gui/worker.hpp"

namespace kk::gui {

// A tile for each size, in the order of the sizes, about as wide as high; together they are `area`. A size of 0 counts as a very small one.
std::vector<CanvasBox> folder_tiles(const std::vector<double>& sizes, CanvasBox area);

// The map of `box` in the current window, with the name and the numbers of each folder where there is room; the rest is told under the mouse.
void draw_folder_map(const BoxView& box, CanvasBox area);

}  // namespace kk::gui
