#include "places.hpp"

#include <algorithm>

namespace kk::gui {

std::pair<char, char> Places::sides(const std::string& a, const std::string& b, bool rows_only) const {
  auto ia = find(a);
  auto ib = find(b);
  if (ia == end() || ib == end()) return {'R', 'L'};
  const Box& A = ia->second;
  const Box& B = ib->second;
  float dx = B.c().x - A.c().x;
  float dy = B.c().y - A.c().y;
  float gap_x = std::max(B.a.x - A.b.x, A.a.x - B.b.x);
  float gap_y = std::max(B.a.y - A.b.y, A.a.y - B.b.y);
  bool horizontal = rows_only || (gap_x > 0 ? gap_y <= 0 || gap_x >= gap_y * 0.6f : gap_y <= 0);
  if (horizontal) return dx >= 0 ? std::pair{'R', 'L'} : std::pair{'L', 'R'};
  return dy >= 0 ? std::pair{'B', 'T'} : std::pair{'T', 'B'};
}

char Places::side_toward(const std::string& unit, ImVec2 p, bool rows_only) const {
  auto it = find(unit);
  if (it == end()) return 'R';
  const Box& bx = it->second;
  ImVec2 c = bx.c();
  float gx = std::max(bx.a.x - p.x, p.x - bx.b.x);
  float gy = std::max(bx.a.y - p.y, p.y - bx.b.y);
  if (rows_only || gx >= gy) return p.x >= c.x ? 'R' : 'L';
  return p.y >= c.y ? 'B' : 'T';
}

bool Places::centers(const std::string& a, const std::string& b, ImVec2* ca, ImVec2* cb) const {
  auto ia = find(a);
  auto ib = find(b);
  if (ia == end() || ib == end()) return false;
  *ca = ia->second.c();
  *cb = ib->second.c();
  return true;
}

}  // namespace kk::gui
