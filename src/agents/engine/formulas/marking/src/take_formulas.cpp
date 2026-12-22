#include <fmt/format.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <mutex>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <vector>

#include "kk/agents/asking.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/marking.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/assembly.hpp"
#include "kk/guarantees/change.hpp"
#include "kk/guarantees/slice.hpp"
#include "kk/project/schema.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

// What the parts of a block need said of them, with the words to say it in.
std::string still_open(const guarantees::Assembly& a, const std::vector<std::string>& blocks) {
  std::string out, words, first;
  for (const auto& old : guarantees::behind(a)) {
    const auto& p = a.parts[old.part];
    if (std::ranges::find(blocks, p.block) == blocks.end()) continue;
    for (const auto* g : old.claims) out += fmt::format("- {}.G{} {}  ev={}\n", p.id(), g->id, g->claim.str(), base::join(g->evidence, ","));
    if (old.rest) out += fmt::format("- {}: code that shows none of its guarantees changed or is new\n", p.id());
    if (!first.empty()) continue;
    first = p.id();
    words = guarantees::words_near(a, old.part);
  }
  if (out.empty()) return {};
  return "The code under these guarantees changed, say in `formula` of the report what is true now:\n" + out +
         "One entry a part: {\"part\": \"" + first +
         "\", \"holds\": [\"G1\"]}; a guarantee that says something else now: \"gives\": [{\"id\": \"G1\", \"claim\": \"...\", \"evidence\": [\"function\"]}], a new one "
         "without the id, one that is gone: \"gone\": [\"G1\"]. Nothing new for a caller: the part alone.\nThe words of the claims (a new one goes into \"words\": "
         "[{\"name\", \"kind\": \"type|cond\", \"is\", \"text\"}]):\n" + words;
}

}  // namespace

std::string take_formulas(Desk& desk, const std::vector<std::string>& blocks, const json& said) {
  if (!desk.cfg.spec.worker_says) return {};
  std::lock_guard lk(desk.mu);
  const auto schema = desk.schema();
  if (!schema || std::ranges::none_of(blocks, [&](const std::string& b) { return schema->find(b) != nullptr && !schema->find(b)->gives.empty(); })) return {};
  const auto opened = open_marks(desk, edit::Marks::Disk::Write);
  if (!opened) {
    spdlog::warn("formulas: {}", opened.error().str());
    return {};
  }
  auto& marks = **opened;
  std::string wrong;
  std::set<std::string> hurt;
  const auto entries = said.is_array() ? said : said.is_object() ? json::array({said}) : json::array();
  for (auto e : entries) {
    if (!e.is_object()) {
      wrong += "- each entry is an object with the part\n";
      continue;
    }
    auto id = base::json_text(e, "part");
    if (id.find(':') == std::string::npos && blocks.size() == 1) id = id.empty() || id == blocks[0] ? blocks[0] : blocks[0] + ":" + id;
    if (std::ranges::find(blocks, id.substr(0, id.rfind(':'))) == blocks.end()) {
      wrong += fmt::format("- '{}' is no part of {}\n", id, base::join(blocks, ", "));
      continue;
    }
    e["whole"] = false;
    const auto d = edit::draft_from_json(e);
    const auto r = d ? marks.write_formula(id, *d) : Result<edit::MarkResult>(std::unexpected(d.error()));
    if (!r) wrong += fmt::format("- {}: {}\n", id, r.error().message);
    else if (!r->problems.empty()) wrong += fmt::format("- {}: {}\n", id, base::join(r->problems, fmt::format("\n- {}: ", id)));
    else for (const auto& o : r->delta.open) hurt.insert(fmt::format("- {} {}\n", o.ref, o.claim));
  }
  std::string out;
  if (!wrong.empty()) out += "What you said of the formulas was not taken:\n" + wrong;
  out += still_open(marks.assembly(), blocks);
  if (!hurt.empty()) {
    out += "Nobody guarantees any more what these rely on:\n";
    for (const auto& h : hurt) out += h;
    out += "Keep what they rely on, or, when the change is meant, put into `left` what they must do now.\n";
  }
  return out;
}

}  // namespace kk::agents
