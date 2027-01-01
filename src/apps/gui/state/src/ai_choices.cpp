#include "kk/gui/ai_choices.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kk/gui/ai_link.hpp"
#include "kk/gui/i18n.hpp"
#include "kk/models/clients.hpp"
#include "kk/models/presets.hpp"
#include "kk/project/config.hpp"

namespace kk::gui {

namespace {

// The three an agent in "auto" goes to by the size of its task (agents.routing), from the small to the large.
constexpr std::array<std::string_view, 3> kBySize = {"cheap", "medium", "strong"};

std::size_t rank(std::string_view tier) { return static_cast<std::size_t>(std::ranges::find(kBySize, tier) - kBySize.begin()); }

std::string purpose(const std::string& tier) {
  switch (rank(tier)) {
    case 0: return tr("small tasks");
    case 1: return tr("medium tasks");
    case 2: return tr("large tasks");
    default: return tier;
  }
}

// AIs of the project with the same of these differ in their model alone.
std::string connection(const project::ModelTier& t) {
  return fmt::format("{}\n{}\n{}\n{}\n{}\n{}", t.provider, t.base_url, t.key_env(), t.bound_client(), t.fallbacks, t.answers);
}

std::string host_of(std::string url) {
  if (const auto p = url.find("://"); p != std::string::npos) url.erase(0, p + 3);
  url.erase(std::min(url.size(), url.find_first_of("/:")));
  return url;
}

std::string title_of(const project::ModelTier& t) {
  if (t.is_mcp()) return t.bound_client().empty() ? std::string(tr("Any MCP client")) : models::mcp_client_name(t.bound_client());
  if (t.provider == "karkas_ai") return "Karkas AI";
  if (t.provider == "anthropic" && t.base_url.empty()) return "Claude";
  for (const auto& p : models::provider_presets()) {
    if (p.provider == t.provider && !p.base_url.empty() && p.base_url == t.base_url) return p.name;
  }
  return t.base_url.empty() ? "OpenAI" : host_of(t.base_url);
}

}  // namespace

bool ModelChoice::means(const std::string& name_of_tier) const { return std::ranges::find(tiers, name_of_tier) != tiers.end(); }

std::vector<ModelGroup> AiLink::client_choices() const {
  std::vector<ModelGroup> out;
  const auto chosen = [&](const std::string& client) {  // the names the blocks have for it
    std::vector<std::string> names;
    for (const auto& [_, name] : cfg_.block_tiers) {
      const auto* t = cfg_.tier(name);
      if (t != nullptr && t->bound_client() == client && std::ranges::find(names, name) == names.end()) names.push_back(name);
    }
    return names;
  };
  for (const auto& kind : models::mcp_client_kinds()) {
    const auto* c = found_.find_client(kind.id);
    const bool ready = c != nullptr && c->connected && c->dead_command.empty();
    const auto names = chosen(kind.id);
    if (kind.id == "generic" || (!ready && names.empty())) continue;
    ModelGroup g{.title = kind.name, .lack = ready ? std::string() : std::string(tr("not connected")), .models = {}};
    g.models.push_back({.tier = kind.id, .name = tr("the model its client has"), .note = {}, .tiers = {kind.id}, .usable = ready});
    for (const auto& o : offers(kind.id)) {
      const auto name = project::with_model(kind.id, o.model);
      g.models.push_back({.tier = name, .name = o.name, .note = {}, .tiers = {name}, .usable = ready});
    }
    for (const auto& name : names) {
      const auto model = model_name(name);
      const auto line = model.empty() ? g.models.begin() : std::ranges::find(g.models, model, &ModelChoice::name);
      if (line == g.models.end()) g.models.push_back({.tier = name, .name = model, .note = {}, .tiers = {name}, .usable = ready});
      else if (!line->means(name)) line->tiers.push_back(name);
    }
    if (g.models.size() == 1) g.models.front().name = g.title;
    out.push_back(std::move(g));
  }
  std::ranges::stable_partition(out, [](const ModelGroup& g) { return g.lack.empty(); });  // who can work stands first
  return out;
}

std::vector<ModelGroup> AiLink::choices() const {
  if (cfg_.tool()) return client_choices();
  struct Entry {
    const std::string* name;
    const project::ModelTier* tier;
  };
  std::vector<Entry> own;
  std::vector<Entry> named;  // "strong:claude-sonnet-5-5": a model of one of them, chosen somewhere
  for (const auto& [name, t] : cfg_.models) (t.of.empty() ? own : named).push_back({&name, &t});
  std::ranges::stable_sort(own, {}, [](const Entry& e) { return std::pair(!e.tier->is_mcp(), rank(*e.name)); });

  std::vector<ModelGroup> out;
  std::vector<std::vector<Entry>> members;
  for (const auto& e : own) {
    const auto same = std::ranges::find_if(members, [&](const auto& m) { return connection(*m.front().tier) == connection(*e.tier); });
    if (same != members.end()) same->push_back(e);
    else members.push_back({e});
  }
  for (const auto& m : members) {
    const auto& first = *m.front().tier;
    ModelGroup g{.title = title_of(first), .lack = {}, .models = {}};
    if (const auto client = first.bound_client(); !client.empty()) {
      const auto* c = found_.find_client(client);
      if (c != nullptr && (!c->connected || !c->dead_command.empty())) g.lack = tr("not connected");
    }
    // Only Claude Code answers in this project: it runs the models of Claude alone (ADR 0024).
    const bool usable = !cfg_.mcp() || !cfg_.mcp_claude_only() || first.is_mcp() || !first.claude_model().empty();
    if (!usable) g.lack = tr("not a Claude model");
    std::vector<std::string> efforts;  // of each line
    for (const auto& e : m) {
      const auto model = model_name(*e.name);
      const auto name = first.provider == "karkas_ai" ? g.title : model.empty() ? std::string(tr("the model its client has")) : model;
      const auto note = m.size() > 1 || rank(*e.name) < kBySize.size() ? purpose(*e.name) : std::string();
      bool there = false;
      for (std::size_t i = 0; i < g.models.size() && !there; ++i) {
        auto& line = g.models[i];
        there = line.name == name && efforts[i] == e.tier->effort;
        if (!there) continue;
        line.tiers.push_back(*e.name);
        line.note += (line.note.empty() ? "" : ", ") + note;
      }
      if (there) continue;
      g.models.push_back({.tier = *e.name, .name = name, .note = note, .tiers = {*e.name}, .usable = usable});
      efforts.push_back(e.tier->effort);
    }
    // The other models of the connection, by the name of the AI that says the least of its own.
    const auto plain = std::ranges::find_if(m, [](const Entry& e) { return e.tier->effort.empty(); });
    const std::string& by = *(plain == m.end() ? m.front() : *plain).name;
    for (const auto& o : offers(by)) {
      if (std::ranges::find(g.models, o.name, &ModelChoice::name) == g.models.end())
        g.models.push_back({.tier = project::with_model(by, o.model), .name = o.name, .note = {}, .tiers = {project::with_model(by, o.model)}, .usable = usable});
    }
    for (const auto& e : named) {
      if (std::ranges::none_of(m, [&](const Entry& o) { return *o.name == e.tier->of; })) continue;
      const auto name = model_name(*e.name);
      const auto line = std::ranges::find(g.models, name, &ModelChoice::name);
      if (line == g.models.end()) g.models.push_back({.tier = *e.name, .name = name, .note = {}, .tiers = {*e.name}, .usable = usable});
      else if (!line->means(*e.name)) line->tiers.push_back(*e.name);
    }
    if (g.models.size() == 1 && first.is_mcp() && model_name(*m.front().name).empty()) g.models.front().name = g.title;
    out.push_back(std::move(g));
  }
  // Two keys of one service: whose it is says the name of the AI.
  for (std::size_t i = 0; i < out.size(); ++i) {
    const auto title = out[i].title;
    if (std::ranges::count(out, title, &ModelGroup::title) < 2) continue;
    for (std::size_t j = i; j < out.size(); ++j) {
      if (out[j].title == title) out[j].title += fmt::format(" ({})", *members[j].front().name);
    }
  }
  return out;
}

std::string AiLink::tier_label(const std::string& tier) const {
  const auto lack = [](const std::string& of) { return of.empty() ? std::string() : ", " + of; };
  const auto groups = choices();
  for (const auto& g : groups) {
    for (const auto& m : g.models) {
      if (!m.means(tier)) continue;
      const auto* t = cfg_.tier(tier);
      if (cfg_.tool()) return (model_name(tier).empty() ? g.title : g.title + ", " + m.name) + lack(g.lack);  // whose chat to open comes first
      // Of a client that chooses by itself its name says more; a name two services have says whose it is.
      if (t != nullptr && t->is_mcp() && model_name(tier).empty()) return g.title + lack(g.lack);
      const bool twice = std::ranges::count_if(groups, [&](const auto& o) { return std::ranges::find(o.models, m.name, &ModelChoice::name) != o.models.end(); }) > 1;
      return m.name + (twice ? ", " + g.title : std::string()) + lack(g.lack);
    }
  }
  return tier + ", " + tr("not connected");
}

}  // namespace kk::gui
