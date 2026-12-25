#include "kk/agents/librarian.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "kk/agents/answer_tools.hpp"
#include "kk/agents/asking.hpp"
#include "kk/agents/desk.hpp"
#include "kk/agents/types.hpp"
#include "kk/base/json_text.hpp"
#include "kk/base/text.hpp"
#include "kk/shop/catalogue.hpp"
#include "kk/shop/wanted.hpp"

namespace kk::agents {

using json = nlohmann::json;

namespace {

constexpr std::size_t kMost = 5;    // blocks a model may name
constexpr std::size_t kShown = 60;  // blocks it reads about: a library grows, a question stays small

// The blocks the filter lets through: those that have to do with the description, then the others, by name.
std::vector<const shop::Node*> shown(const shop::Catalogue& c, const shop::Wanted& w) {
  std::vector<const shop::Node*> out;
  for (const auto& h : shop::match(c, w)) out.push_back(h.node);
  for (const auto& n : c.nodes) {
    if (shop::passes(c, n, w.filter) && std::ranges::find(out, &n) == out.end()) out.push_back(&n);
  }
  if (out.size() > kShown) out.resize(kShown);
  return out;
}

std::string about(const shop::Catalogue& c, const shop::Node& n) {
  auto out = fmt::format("- {}: {}\n", n.id, n.purpose);
  if (!n.block) {
    std::vector<std::string> brings;
    for (const auto* x : shop::with_taken(c, n)) brings.push_back(x->id);
    return out + "  brings: " + base::join(brings, ", ") + "\n";
  }
  std::vector<std::string> functions, gives;
  for (const auto& p : n.block->ports) functions.push_back(p.signature());
  for (const auto& i : n.block->invs) gives.push_back(i.text);
  out += "  functions: " + base::join(functions, "; ") + "\n  guarantees: " + base::join(gives, "; ") + "\n";
  for (const auto& x : n.bases) out += fmt::format("  on {}: {}\n", x.id, x.text);
  return out;
}

Tool blocks_tool() {
  const auto text = [](const char* what) { return json{{"type", "string"}, {"description", what}}; };
  const json schema = {{"type", "object"},
                       {"properties",
                        {{"blocks",
                          {{"type", "array"},
                           {"description", "the blocks that fit, the best first; empty when none does"},
                           {"items",
                            {{"type", "object"},
                             {"properties",
                              {{"block", text("its name as it stands in the list")},
                               {"base", text("what its code has to stand on, when the description needs it")},
                               {"why", text("one sentence: what of the description it does")},
                               {"lacks", text("what of the description it does not do")}}},
                             {"required", {"block", "why"}}}}}},
                         {"missing", text("no block fits: what a new one would have to do")}}},
                       {"required", {"blocks"}}};
  return {"blocks", "Finish: the blocks of the library that fit the description.", schema.dump()};
}

// Reads the answer into `out`; what is wrong with it, "" when nothing is.
std::string read(const shop::Catalogue& c, const std::vector<const shop::Node*>& read_about, const shop::Filter& filter, const json& answer, Advised& out) {
  out.blocks.clear();
  out.missing = base::json_text(answer, "missing");
  if (!answer.is_object() || !answer.contains("blocks") || !answer["blocks"].is_array()) return "- blocks is no list";
  std::string wrong;
  for (const auto& b : answer["blocks"]) {
    Advice a{base::json_text(b, "block"), base::json_text(b, "base"), base::json_text(b, "why"), base::json_text(b, "lacks")};
    const auto* n = c.find(a.node);
    if (n == nullptr || std::ranges::find(read_about, n) == read_about.end()) {
      wrong += fmt::format("- '{}' is none of the blocks you were given\n", a.node);
      continue;
    }
    if (std::ranges::find(out.blocks, a.node, &Advice::node) != out.blocks.end()) wrong += fmt::format("- {} is named twice\n", a.node);
    if (a.base.empty()) a.base = n->block && n->stands_on(filter.base) != nullptr ? filter.base : "";
    if (!a.base.empty() && n->stands_on(a.base) == nullptr) {
      std::vector<std::string> bases;
      for (const auto& x : n->bases) bases.push_back(x.id);
      wrong += fmt::format("- {} has no code on '{}'{}\n", a.node, a.base, bases.empty() ? ": leave base out" : ", there is some on " + base::join(bases, ", "));
    }
    if (a.why.empty()) wrong += fmt::format("- say why {} fits\n", a.node);
    out.blocks.push_back(std::move(a));
  }
  if (out.blocks.size() > kMost) wrong += fmt::format("- {} blocks: name the {} that fit best\n", out.blocks.size(), kMost);
  if (out.blocks.empty() && wrong.empty() && out.missing.empty()) wrong += "- no block fits: say in missing what a new one would have to do\n";
  return std::string(base::trim(wrong));
}

}  // namespace

Result<Advised> advise(Desk& desk, const shop::Catalogue& c, const shop::Wanted& wanted, const std::string& language) {
  if (!wanted.described()) return fail("shop", "describe the block that is needed: in a few words, by its functions or by what it guarantees");
  const auto blocks = shown(c, wanted);
  if (blocks.empty()) return fail("shop", "the filter leaves no block of the library");
  std::string text = "--- the description\n" + shop::to_text(wanted) + "--- the blocks of the library\n";
  for (const auto* n : blocks) text += about(c, *n);
  Advised out;
  AnswerToolHost host(blocks_tool(), [&](const json& j) { return read(c, blocks, wanted.filter, j, out); }, kAnswerRepeats);
  Asker asker(desk);
  const auto res = asker.ask({.role = "librarian",
                              .system = desk.prompt("librarian", {{"most", std::to_string(kMost)}, {"language", language.empty() ? "the language of the description" : language}}),
                              .text = text}, host);
  if (!host.taken()) return res.outcome == "cancelled" ? fail("cancelled", "stopped by the user") : fail("shop", "the library was not looked through: " + no_answer(res, host));
  out.model = res.model;
  out.tokens = asker.tokens();
  out.cost = asker.cost();
  return out;
}

}  // namespace kk::agents
