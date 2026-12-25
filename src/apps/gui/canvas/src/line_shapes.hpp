#pragma once
// The shapes of the schema's lines, in canvas units: curves, pieces with right angles, where a bend lies. No window needed.
#include <imgui.h>

#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace kk::gui {

using Seg = std::array<ImVec2, 4>;                           // one cubic piece
using Mids = std::vector<std::pair<ImVec2, std::size_t>>;  // the "+" handles of a line: where, and the place a new point takes

ImVec2 point_at(const Seg& s, float t);

// A bend of a line is kept in the frame of the centers A, B of its two blocks: u along A→B, v
// across it, both in lengths of AB. Moving a block moves, turns and scales the curve with it; the
// side a line leaves on (which follows the bend) does not move the bend.
ImVec2 bend_point(ImVec2 a, ImVec2 b, ImVec2 r);
ImVec2 bend_rel(ImVec2 a, ImVec2 b, ImVec2 p);

float segment_distance(ImVec2 p, ImVec2 a, ImVec2 b);

// How far the control points of a curve from `a` to `b` stand from its ends (as the node editor does).
float ease(ImVec2 a, ImVec2 b, float strength);

// A smooth curve through the points `q`; it leaves along `da` and enters along `db`.
void spline(const std::vector<ImVec2>& q, ImVec2 da, ImVec2 db, float strength, std::vector<Seg>& out);

// Level and upright pieces through `pts` with rounded corners, as cubic pieces (hover, menus and flow
// arrows work on them as on any line).
void rounded(const std::vector<ImVec2>& pts, std::vector<Seg>& out);

// A line routed by "Arrange" (ADR 0042): its first and last piece level at its sockets. False when its
// corners are no longer at right angles (a block was moved alone): it is then drawn another way.
bool ortho_path(const std::vector<ImVec2>& q, std::vector<Seg>& out);

// Lines with right angles (ADR 0043): from its socket along the socket's axis, to each of its points
// along one axis and then the other, into the far socket along that socket's axis (a step half way
// when both sockets face the same axis). The "+" handles: the middle of the longest piece between two
// of its points.
bool square_path(const std::vector<ImVec2>& q, ImVec2 da, ImVec2 db, std::vector<Seg>& out, Mids& mids);

}  // namespace kk::gui
