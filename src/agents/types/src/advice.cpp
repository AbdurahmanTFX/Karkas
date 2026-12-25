#include "kk/agents/advice.hpp"

#include <nlohmann/json.hpp>
#include <utility>

#include "kk/base/json_text.hpp"

namespace kk::agents {

using json = nlohmann::json;

std::string to_json(const Advised& a) {
  auto blocks = json::array();
  for (const auto& x : a.blocks) blocks.push_back({{"block", x.node}, {"base", x.base}, {"why", x.why}, {"lacks", x.lacks}});
  return base::dump_json({{"blocks", std::move(blocks)}, {"missing", a.missing}, {"model", a.model}, {"cost", a.cost}});
}

std::optional<Advised> read_advised(std::string_view line) {
  const auto j = json::parse(line, nullptr, false);
  if (!j.is_object() || !j.contains("blocks") || !j["blocks"].is_array()) return std::nullopt;
  Advised a;
  for (const auto& x : j["blocks"]) {
    if (const auto node = base::json_str(x, "block"); !node.empty()) a.blocks.push_back({node, base::json_str(x, "base"), base::json_str(x, "why"), base::json_str(x, "lacks")});
  }
  a.missing = base::json_str(j, "missing");
  a.model = base::json_str(j, "model");
  if (j.contains("cost") && j["cost"].is_number()) a.cost = j["cost"].get<double>();
  return a;
}

}  // namespace kk::agents
