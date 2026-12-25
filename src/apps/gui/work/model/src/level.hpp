#pragma once
// The picture of a level: which blocks it has, how big they are and where they stand.
#include "kk/layout/layout.hpp"

namespace kk::gui {

struct Model;

// The graph, the places and the groups opened in place of `m`, from its snapshot and its request.
void lay_out(Model& m, const layout::LayoutStore& store, layout::ILayoutEngine& engine);

}  // namespace kk::gui
