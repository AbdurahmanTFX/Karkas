#include "node_text.hpp"

#include <imgui.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include "kk/base/text.hpp"

namespace kk::gui {

std::uintptr_t hid(std::string_view s) {
  auto h = static_cast<std::uintptr_t>(base::fnv1a64(s) & 0x7fffffffffffULL);
  return h == 0 ? 1 : h;
}

namespace {

std::string fit_uncached(const std::string& s, float width) {
  if (ImGui::CalcTextSize(s.c_str()).x <= width) return s;
  const std::string ell = "…";
  if (ImGui::CalcTextSize(ell.c_str()).x > width) return {};
  std::size_t lo = 0;
  std::size_t hi = s.size();
  while (lo < hi) {
    std::size_t mid = (lo + hi + 1) / 2;
    while (mid > 0 && (static_cast<unsigned char>(s[mid]) & 0xC0) == 0x80) --mid;  // UTF-8 boundary
    if (mid <= lo) break;
    if (ImGui::CalcTextSize((s.substr(0, mid) + ell).c_str()).x <= width) {
      lo = mid;
    } else {
      hi = mid - 1;
      while (hi > lo && (static_cast<unsigned char>(s[hi]) & 0xC0) == 0x80) --hi;
    }
  }
  return s.substr(0, lo) + ell;
}

}  // namespace

std::string fit(const std::string& s, float width) {
  static std::unordered_map<std::string, std::string> cache;
  if (cache.size() > 50000) cache.clear();
  std::string key = s;
  key += '\x1f';
  key += std::to_string(static_cast<int>(width * 2.0f));
  key += '\x1f';
  key += std::to_string(static_cast<int>(ImGui::GetFontSize() * 10.0f));
  auto it = cache.find(key);
  if (it != cache.end()) return it->second;
  return cache.emplace(std::move(key), fit_uncached(s, width)).first->second;
}

}  // namespace kk::gui
