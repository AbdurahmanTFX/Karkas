#pragma once
// Where a block of the library comes that is let go over the schema (docs/adr/0108): on a group into that group, on a block into its group,
// called by it, on the empty place into the group it lies in.
#include <imgui.h>

#include <string>
#include <vector>

#include "places.hpp"

namespace kk::gui {

struct DropBox {
  std::string id;
  bool group = false;  // closed: what comes into it is not seen here
  Box box;
};

struct DropSpot {
  std::string into;  // a group; "" = the top
  std::string user;  // the block that will call it
  std::string unit;  // the block or the group under the mouse
  bool here = true;  // it will stand on this level, at `at`
  ImVec2 at{0, 0};   // its upper left corner, over no other block
};

// `level`: the group whose level is shown; `frame`: the group opened in place around the mouse, "" when there is none; `view`: what is seen.
DropSpot drop_spot(const std::vector<DropBox>& blocks, const std::string& level, const std::string& frame, ImVec2 mouse, ImVec2 size, const Box& view);

// The place nearest to `center` where a box of `size` covers none of these: its upper left corner. Outside `view` only when there is no room in it.
ImVec2 free_place(const std::vector<DropBox>& blocks, ImVec2 center, ImVec2 size, const Box& view);

}  // namespace kk::gui
