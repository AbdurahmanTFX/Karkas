#include "bends.hpp"

#include <cmath>
#include <fstream>
#include <nlohmann/json.hpp>
#include <system_error>
#include <utility>

namespace kk::gui {

Bends::Bends(std::filesystem::path file) : file_(std::move(file)) {
  std::ifstream in(file_);
  if (!in) return;
  auto j = nlohmann::json::parse(in, nullptr, false);
  if (!j.is_object()) return;
  if (auto o = j.find("#ortho"); o != j.end() && o->is_array()) {
    for (const auto& k : *o) {
      if (k.is_string()) ortho.insert(k.get<std::string>());
    }
  }
  for (const auto& [key, v] : j.items()) {
    if (!v.is_array() || key == "#ortho") continue;
    std::vector<ImVec2> pts;
    for (const auto& p : v) {
      if (p.is_array() && p.size() == 2 && p[0].is_number() && p[1].is_number()) pts.emplace_back(p[0].get<float>(), p[1].get<float>());
    }
    if (!pts.empty()) points[key] = std::move(pts);
  }
}

void Bends::straighten(const std::string& key) {
  points.erase(key);
  ortho.erase(key);
}

// {"<kind>|<block a>|<block b>[|ports]": [[u, v], ...], "#ortho": [keys]}
void Bends::save() const {
  nlohmann::json j = nlohmann::json::object();
  for (const auto& [key, pts] : points) {
    auto a = nlohmann::json::array();
    for (const auto& p : pts) {
      a.push_back({std::round(static_cast<double>(p.x) * 1000.0) / 1000.0, std::round(static_cast<double>(p.y) * 1000.0) / 1000.0});
    }
    j[key] = std::move(a);
  }
  auto routed = nlohmann::json::array();
  for (const auto& key : ortho) {
    if (points.contains(key)) routed.push_back(key);
  }
  if (!routed.empty()) j["#ortho"] = std::move(routed);
  std::error_code ec;
  std::filesystem::create_directories(file_.parent_path(), ec);
  auto tmp = file_;
  tmp += ".tmp";
  {
    std::ofstream out(tmp);
    if (!out) return;
    out << j.dump(2) << "\n";
  }
  std::filesystem::rename(tmp, file_, ec);
}

}  // namespace kk::gui
