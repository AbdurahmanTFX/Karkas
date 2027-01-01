#include "kk/project/config.hpp"

#include "kk/project/block_ai.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <functional>
#include <set>
#include <toml++/toml.hpp>

#include "kk/base/editor.hpp"
#include "kk/base/error.hpp"
#include "kk/base/paths.hpp"
#include "kk/base/platform.hpp"
#include "kk/base/text.hpp"
#include "kk/project/own_agents.hpp"

namespace kk::project {

const ModelTier* Config::tier(std::string_view name) const {
  auto it = models.find(std::string(name));
  return it == models.end() ? nullptr : &it->second;
}

bool looks_like_secret(std::string_view s) {
  s = base::trim(s);
  if (s.empty()) return false;
  // Prefixes of the keys of the common providers (OpenAI / DeepSeek / OpenRouter / Anthropic "sk-", Groq, xAI,
  // Google, GitHub, Hugging Face, Slack, AWS, NVIDIA, Perplexity, Replicate, Stripe-like "pk_" / "rk_").
  static constexpr std::array<std::string_view, 16> kPrefixes = {"sk-",  "sk_",         "gsk_", "xai-",   "AIza",  "ghp_",
                                                                 "gho_", "github_pat_", "hf_",  "xox",    "nvapi-", "pplx-",
                                                                 "r8_",  "pk_",         "rk_",  "Bearer "};
  for (auto p : kPrefixes) {
    if (s.starts_with(p)) return true;
  }
  // An AWS access key id: AKIA / ASIA and 16 more capitals or digits.
  if (s.size() == 20 && (s.starts_with("AKIA") || s.starts_with("ASIA")) && s.find('_') == std::string_view::npos) return true;
  bool digit = false;
  bool lower = false;
  bool underscore = false;
  bool other = false;
  for (char c : s) {
    if (c >= '0' && c <= '9') {
      digit = true;
    } else if (c >= 'a' && c <= 'z') {
      lower = true;
    } else if (c == '_') {
      underscore = true;
    } else if (!(c >= 'A' && c <= 'Z')) {
      other = true;
    }
  }
  // A variable name is short words in capitals; a key is a long run of mixed letters and digits.
  if (s.size() >= 20 && digit && lower) return true;
  if (s.size() >= 24 && digit && !underscore) return true;
  return s.size() >= 32 && (lower || other);
}

bool is_env_var_name(std::string_view s) {
  if (s.empty() || s.size() > 64 || (s[0] >= '0' && s[0] <= '9')) return false;
  for (char c : s) {
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return !looks_like_secret(s);
}

std::string key_env_problem(std::string_view s) {
  if (s.empty() || is_env_var_name(s)) return {};
  if (looks_like_secret(s)) {
    return "api_key_env holds what looks like the API key itself, not the name of an environment variable: delete it from "
           "karkas.toml, revoke that key at the provider, put a new one into an environment variable and name the variable "
           "here (like DEEPSEEK_API_KEY)";
  }
  return "api_key_env must be the name of an environment variable: A-Z, 0-9 and _, not a digit first (like DEEPSEEK_API_KEY)";
}

std::string ModelTier::key_env() const {
  if (provider == "mcp" || provider == "karkas_ai") return {};  // MCP needs no key; Karkas AI uses the login
  if (!api_key_env.empty()) return api_key_env;
  return provider == "openai_compat" ? "OPENAI_API_KEY" : "ANTHROPIC_API_KEY";
}

std::string ModelTier::bound_client() const {
  if (!is_mcp() || mcp_client == "any" || mcp_client == "generic") return {};
  return mcp_client;
}

std::optional<ModelTier> Config::role_tier(std::string_view name) const {
  if (const auto* t = tier(name)) return *t;
  if (!mcp()) return std::nullopt;
  ModelTier out;
  out.provider = "mcp";
  if (!mcp_claude_only()) {
    out.model = name.empty() ? "mcp" : std::string(name);
    return out;
  }
  if (const auto* t = tier("mcp_claude"); t != nullptr && t->is_mcp()) return *t;
  out.mcp_client = "claude";
  return out;
}

bool Config::has_mcp_tier() const {
  if (mcp()) return true;
  for (const auto& [_, t] : models) {
    if (t.is_mcp()) return true;
  }
  return false;
}

std::string ModelTier::claude_model() const { return provider == "anthropic" ? model : std::string(); }

std::string subagent_name(std::string_view tier) {
  std::string out = "karkas-";
  for (char c : tier) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    out += (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ? c : '-';
  }
  return out;
}

int block_level(std::string_view block) {
  if (block.empty() || block == "root") return 0;
  return 1 + static_cast<int>(std::count(block.begin(), block.end(), '.'));
}

namespace {
// The work on a leaf, and the look through the library, which is about no level at all.
bool leaf_role(std::string_view role) {
  static const std::set<std::string, std::less<>> kRoles = {"worker", "tester", "integration_tester", "composer", "marker", "critic", "linker", "librarian"};
  return kRoles.contains(role);
}
}  // namespace

namespace {

// The longest path of `map` that is the block itself or one of its ancestors and says something; "" when there is none.
std::string closest(const std::map<std::string, std::string>& map, std::string_view block) {
  std::string best;
  for (const auto& [path, value] : map) {
    const bool covers = block == path || (block.starts_with(path) && block.size() > path.size() && block[path.size()] == '.');
    if (covers && path.size() >= best.size() && !value.empty()) best = path;
  }
  return best;
}

}  // namespace

std::string Config::effort(std::string_view block, std::string_view role, std::string_view tier_name) const {
  if (block == "root") block = "";
  if (!task_effort.empty()) return task_effort;
  if (const auto best = closest(block_effort, block); !best.empty()) return block_effort.at(best);
  if (!leaf_role(role) || levels_for_leaves) {
    if (const auto it = level_effort.find(block_level(block)); it != level_effort.end() && !it->second.empty()) return it->second;
  }
  if (const auto it = role_effort.find(std::string(role)); it != role_effort.end() && !it->second.empty()) return it->second;
  const auto* t = tier(tier_name);
  return t == nullptr ? std::string() : t->effort;
}

std::optional<BlockAi> block_ai(const Config& cfg, std::string_view block) {
  if (block == "root") block = "";
  const auto best = closest(cfg.block_tiers, block);
  const auto* t = best.empty() ? nullptr : cfg.tier(cfg.block_tiers.at(best));
  if (t == nullptr || t->bound_client().empty()) return std::nullopt;
  const auto thinks = closest(cfg.block_effort, block);
  return BlockAi{.client = t->bound_client(), .model = t->model, .effort = thinks.empty() ? t->effort : cfg.block_effort.at(thinks), .block = best};
}

Pin Config::pin(std::string_view block, std::string_view role) const {
  if (block == "root") block = "";
  if (!task_tier.empty()) return {task_tier, "task"};
  if (const auto best = closest(block_tiers, block); !best.empty()) return {block_tiers.at(best), "block " + best};
  if (leaf_role(role) && !levels_for_leaves) return {};
  int lv = block_level(block);
  if (auto it = levels.find(lv); it != levels.end() && !it->second.empty()) return {it->second, fmt::format("level {}", lv)};
  return {};
}

std::string Config::assistant_tier() const {
  const auto named = [this](const std::string& role) {
    const auto it = roles.find(role);
    return it == roles.end() || it->second == "auto" ? std::string() : it->second;
  };
  if (!task_tier.empty()) return task_tier;
  if (auto own = named("assistant"); !own.empty()) return own;
  if (auto project = pin(""); !project.tier.empty()) return project.tier;
  const auto agents = named("orchestrator");
  if (!agents.empty() && agents != "strong") return agents;
  return models.contains("medium") ? "medium" : "strong";
}

namespace {

template <class T>
void get(const toml::table& t, std::string_view section, std::string_view key, T& out) {
  const auto* sec = t.get_as<toml::table>(section);
  if (sec == nullptr) return;
  if constexpr (std::is_same_v<T, std::string>) {
    if (auto v = (*sec)[key].value<std::string>()) out = *v;
  } else if constexpr (std::is_same_v<T, bool>) {
    if (auto v = (*sec)[key].value<bool>()) out = *v;
  } else if constexpr (std::is_floating_point_v<T>) {
    if (auto v = (*sec)[key].value<double>()) out = static_cast<T>(*v);
  } else {
    if (auto v = (*sec)[key].value<long long>()) out = static_cast<T>(*v);
  }
}

// [levels] and [blocks] of `t`, in [mcp] and [effort] too; "" takes a value of the user's file back.
VoidResult parse_places(const toml::table& t, std::map<int, std::string>& levels, std::map<std::string, std::string>& blocks, std::string_view prefix,
                        std::string_view file) {
  if (const auto* lv = t.get_as<toml::table>("levels")) {
    for (const auto& [name, node] : *lv) {
      std::string key(name.str());
      int n = -1;
      auto [p, ec] = std::from_chars(key.data(), key.data() + key.size(), n);
      if (ec != std::errc() || p != key.data() + key.size() || n < 0 || n > 16) {
        return fail("config", fmt::format("[{}levels] keys are tree levels 0..16, got \"{}\"", prefix, key), SourceLoc{std::string(file), 0, 0});
      }
      if (auto v = node.value<std::string>()) {
        if (v->empty()) levels.erase(n);
        else levels[n] = *v;
      }
    }
  }
  if (const auto* bl = t.get_as<toml::table>("blocks")) {
    for (const auto& [name, node] : *bl) {
      std::string key(name.str());
      if (!base::is_block_path(key)) {
        return fail("config", fmt::format("[{}blocks] keys are block paths, got \"{}\"", prefix, key), SourceLoc{std::string(file), 0, 0});
      }
      if (auto v = node.value<std::string>()) {
        if (v->empty()) blocks.erase(key);
        else blocks[key] = *v;
      }
    }
  }
  return {};
}

// [roles] [levels] [blocks] and [routing] escalate of `t` into `out` (`prefix` names the
// sections in messages: "" or "mcp.").
VoidResult parse_maps(const toml::table& t, ModelMaps& out, std::string_view prefix, std::string_view file) {
  if (const auto* roles = t.get_as<toml::table>("roles")) {
    for (const auto& [name, node] : *roles) {
      if (auto v = node.value<std::string>()) out.roles[std::string(name.str())] = *v;
    }
  }
  if (auto r = parse_places(t, out.levels, out.block_tiers, prefix, file); !r) return r;
  if (const auto* rt = t.get_as<toml::table>("routing")) {
    if (auto v = (*rt)["task"].value<std::string>()) out.task = *v;
    if (const auto* arr = rt->get_as<toml::array>("escalate")) {
      out.escalate.clear();
      for (const auto& n : *arr) {
        if (auto v = n.value<std::string>()) out.escalate.push_back(*v);
      }
    }
  }
  return {};
}

}  // namespace

std::string with_model(std::string_view tier, std::string_view model) { return model.empty() ? std::string(tier) : fmt::format("{}:{}", tier, model); }

namespace {

// Every "claude:sonnet" that stands at a place becomes an AI: the one before the colon with the model behind it. One whose AI is not there
// stays a name nobody has, as any other.
void add_named_models(Config& cfg) {
  std::erase_if(cfg.models, [](const auto& m) { return !m.second.of.empty(); });
  const auto add = [&](const std::string& name) {
    const auto colon = name.find(':');
    if (colon == std::string::npos || colon + 1 == name.size() || cfg.models.contains(name)) return;
    const auto base = cfg.models.find(name.substr(0, colon));
    if (base == cfg.models.end()) return;
    auto tier = base->second;
    tier.model = name.substr(colon + 1);
    tier.of = base->first;
    cfg.models.emplace(name, std::move(tier));
  };
  for (const auto* maps : {&cfg.api_maps, &cfg.mcp_maps}) {
    for (const auto& [_, t] : maps->roles) add(t);
    for (const auto& [_, t] : maps->levels) add(t);
    for (const auto& [_, t] : maps->block_tiers) add(t);
    for (const auto& t : maps->escalate) add(t);
    add(maps->task);
  }
}

}  // namespace

void activate_mode(Config& cfg) {
  const ModelMaps& m = cfg.mcp() ? cfg.mcp_maps : cfg.api_maps;
  cfg.roles = m.roles;
  cfg.levels = m.levels;
  cfg.block_tiers = m.block_tiers;
  cfg.escalate = m.escalate;
  cfg.task_tier = m.task;
}

std::string Config::map_section(std::string_view map) const { return (mcp() ? "mcp." : "") + std::string(map); }

ModelMaps mcp_maps_from_api(const Config& cfg) {
  // Claude tiers, weakest first: the standard names, then any other Anthropic tier.
  std::vector<std::string> claude;
  for (const char* n : {"cheap", "medium", "strong"}) {
    if (const auto* t = cfg.tier(n); t != nullptr && !t->claude_model().empty()) claude.emplace_back(n);
  }
  for (const auto& [name, t] : cfg.models) {
    if (t.of.empty() && !t.claude_model().empty() && std::find(claude.begin(), claude.end(), name) == claude.end()) claude.push_back(name);
  }
  ModelMaps out;
  if (claude.empty()) {
    // Non-Claude project (ADR 0055): keep the API maps as-is so mode mcp mirrors them.
    if (!cfg.mcp_claude_only()) return cfg.api_maps;
    return out;
  }
  std::vector<std::string> chain = cfg.api_maps.escalate;
  if (chain.empty()) {
    for (const char* n : {"local", "cheap", "medium", "strong"}) {
      if (cfg.tier(n) != nullptr) chain.emplace_back(n);
    }
  }
  auto fit = [&](const std::string& tier) -> std::string {
    if (tier.empty() || tier == "auto") return tier;
    if (const auto* t = cfg.tier(tier); t != nullptr && !t->claude_model().empty()) return tier;
    auto it = std::find(chain.begin(), chain.end(), tier);
    if (it == chain.end()) return claude.size() > 1 ? claude[claude.size() / 2] : claude.front();
    auto i = static_cast<double>(it - chain.begin());
    auto n = static_cast<double>(chain.size());
    auto k = static_cast<double>(claude.size());
    auto pos = n <= 1 ? k - 1 : std::round(i * (k - 1) / (n - 1));
    return claude[static_cast<std::size_t>(pos)];
  };
  for (const auto& [role, tier] : cfg.api_maps.roles) out.roles[role] = fit(tier);
  for (const auto& [level, tier] : cfg.api_maps.levels) out.levels[level] = fit(tier);
  for (const auto& [block, tier] : cfg.api_maps.block_tiers) out.block_tiers[block] = fit(tier);
  out.escalate = claude;
  return out;
}

VoidResult apply_config_text(Config& cfg, std::string_view text, std::string_view file) {
  toml::table t;
  try {
    t = toml::parse(text, file);
  } catch (const toml::parse_error& e) {
    return fail("config", std::string(e.description()),
                SourceLoc{std::string(file), static_cast<int>(e.source().begin.line),
                          static_cast<int>(e.source().begin.column)});
  }
  get(t, "project", "lang", cfg.lang);
  get(t, "project", "build", cfg.build);
  get(t, "project", "build_dir", cfg.build_dir);
  get(t, "project", "cmake_args", cfg.cmake_args);
  get(t, "project", "build_command", cfg.build_command);
  get(t, "project", "verify_command", cfg.verify_command);
  get(t, "project", "compile_commands", cfg.compile_commands);
  get(t, "project", "run_command", cfg.run_command);
  get(t, "test", "command", cfg.test_command);
  get(t, "test", "block_command", cfg.test_block_command);
  get(t, "test", "dir", cfg.test_dir);
  get(t, "test", "guide", cfg.test_guide);
  if (auto b = t["done"]["start"].value<bool>()) cfg.done_start = *b;
  if (auto v = t["done"]["start"].value<std::string>()) cfg.done_start = *v == "true" || *v == "on" || *v == "1";  // the window writes strings
  get(t, "done", "wait_s", cfg.done_wait_s);
  cfg.done_wait_s = std::clamp(cfg.done_wait_s, 1, 60);

  if (const auto* models = t.get_as<toml::table>("models")) {
    for (const auto& [name, node] : *models) {
      const auto* m = node.as_table();
      if (m == nullptr) continue;
      ModelTier& tier = cfg.models[std::string(name.str())];
      if (auto v = (*m)["provider"].value<std::string>()) tier.provider = *v;
      if (auto v = (*m)["model"].value<std::string>()) tier.model = *v;
      if (auto v = (*m)["base_url"].value<std::string>()) tier.base_url = *v;
      if (auto v = (*m)["effort"].value<std::string>()) tier.effort = *v;
      if (auto v = (*m)["fallbacks"].value<std::string>()) tier.fallbacks = *v;
      if (auto v = (*m)["answers"].value<std::string>()) tier.answers = *v;
      if (tier.answers != "tools" && tier.answers != "schema") {
        return fail("config", fmt::format("[models.{}] answers must be \"tools\" or \"schema\", got \"{}\"", name.str(), tier.answers), SourceLoc{std::string(file), 0, 0});
      }
      if (tier.answers == "schema" && !tier.by_schema()) {
        return fail("config", fmt::format("[models.{}] answers = \"schema\" needs provider = \"openai_compat\", got \"{}\"", name.str(), tier.provider), SourceLoc{std::string(file), 0, 0});
      }
      if (auto v = (*m)["api_key_env"].value<std::string>()) {
        // A key pasted where its variable's name belongs is not kept, not even in memory (ADR 0057).
        tier.key_env_error = key_env_problem(*v);
        tier.api_key_env = tier.key_env_error.empty() ? *v : std::string();
      }
      if (auto v = (*m)["client"].value<std::string>()) tier.mcp_client = *v;
    }
  }
  // The model maps: [roles] [levels] [blocks] [routing] escalate for the "api" mode, the same
  // under [mcp.*] for the "mcp" mode (ADR 0024).
  if (auto r = parse_maps(t, cfg.api_maps, "", file); !r) return r;
  if (const auto* mcp = t.get_as<toml::table>("mcp")) {
    if (auto r = parse_maps(*mcp, cfg.mcp_maps, "mcp.", file); !r) return r;
  }
  get(t, "routing", "cheap_max", cfg.cheap_max);
  get(t, "routing", "medium_max", cfg.medium_max);
  get(t, "routing", "attempts_before_escalation", cfg.attempts_before_escalation);
  get(t, "routing", "self_tune", cfg.self_tune);
  {
    std::string levels_for;
    get(t, "routing", "levels_for", levels_for);
    if (!levels_for.empty() && levels_for != "decisions" && levels_for != "all") {
      return fail("config", "[routing] levels_for must be \"decisions\" or \"all\"", SourceLoc{std::string(file), 0, 0});
    }
    if (!levels_for.empty()) cfg.levels_for_leaves = levels_for == "all";
  }
  if (const auto* ef = t.get_as<toml::table>("effort")) {
    for (const auto& [name, node] : *ef) {
      if (auto v = node.value<std::string>()) (name.str() == "task" ? cfg.task_effort : cfg.role_effort[std::string(name.str())]) = *v;
    }
    if (auto r = parse_places(*ef, cfg.level_effort, cfg.block_effort, "effort.", file); !r) return r;
  }

  get(t, "limits", "max_steps_worker", cfg.max_steps_worker);
  get(t, "limits", "max_steps_repair", cfg.max_steps_repair);
  get(t, "limits", "max_steps_navigator", cfg.max_steps_navigator);
  get(t, "limits", "max_steps_orchestrator", cfg.max_steps_orchestrator);
  get(t, "limits", "max_steps_architect", cfg.max_steps_architect);
  get(t, "limits", "max_steps_tester", cfg.max_steps_tester);
  get(t, "limits", "max_steps_designer", cfg.max_steps_designer);
  get(t, "limits", "max_steps_assistant", cfg.max_steps_assistant);
  get(t, "limits", "max_tokens_per_run", cfg.max_tokens_per_run);
  get(t, "limits", "max_parallel_agents", cfg.max_parallel_agents);
  get(t, "limits", "chat_tokens", cfg.chat_tokens);
  get(t, "limits", "read_bytes", cfg.read_bytes);
  get(t, "limits", "ask_code_bytes", cfg.ask_code_bytes);
  get(t, "limits", "one_session_blocks", cfg.one_session_blocks);
  get(t, "limits", "max_parallel_builds", cfg.max_parallel_builds);
  get(t, "limits", "silence_s", cfg.silence_s);
  get(t, "limits", "request_timeout_s", cfg.request_timeout_s);
  get(t, "limits", "run_timeout_s", cfg.run_timeout_s);
  get(t, "limits", "max_output_tokens", cfg.max_output_tokens);
  get(t, "limits", "max_output_tokens_routing", cfg.max_output_tokens_routing);

  get(t, "cache", "ttl", cfg.cache_ttl);
  get(t, "agents", "auto_approve", cfg.auto_approve);
  get(t, "agents", "mode", cfg.agents_mode);
  get(t, "agents", "client", cfg.mcp_client);
  get(t, "agents", "mcp_wait_s", cfg.mcp_wait_s);
  if (auto b = t["agents"]["launch"].value<bool>()) cfg.mcp_launch = *b ? "auto" : "off";
  get(t, "agents", "launch", cfg.mcp_launch);
  get(t, "agents", "launch_command", cfg.mcp_launch_command);
  get(t, "agents", "launch_template", cfg.mcp_launch_template);
  get(t, "agents", "launch_budget_usd", cfg.mcp_launch_budget_usd);
  if (cfg.agents_mode != "tool" && cfg.agents_mode != "api" && cfg.agents_mode != "mcp") {
    return fail("config", fmt::format("[agents] mode must be \"tool\", \"api\" or \"mcp\", got \"{}\"", cfg.agents_mode),
                SourceLoc{std::string(file), 0, 0});
  }
  if (cfg.mcp_client != "any" && cfg.mcp_client != "claude") {
    return fail("config", fmt::format("[agents] client must be \"any\" or \"claude\", got \"{}\"", cfg.mcp_client),
                SourceLoc{std::string(file), 0, 0});
  }
  if (cfg.mcp_launch == "on" || cfg.mcp_launch == "true") cfg.mcp_launch = "auto";
  if (cfg.mcp_launch == "off" || cfg.mcp_launch == "false") cfg.mcp_launch.clear();
  if (!cfg.mcp_launch.empty() && cfg.mcp_launch != "auto" && cfg.mcp_launch != "claude" && cfg.mcp_launch != "agy" &&
      cfg.mcp_launch != "codex" && cfg.mcp_launch != "gemini" && cfg.mcp_launch != "qwen" && cfg.mcp_launch != "opencode" &&
      cfg.mcp_launch != "custom") {
    return fail("config",
                fmt::format("[agents] launch must be \"auto\" (true), \"off\" (false), \"claude\", \"agy\", \"codex\", "
                            "\"gemini\", \"qwen\", \"opencode\" or \"custom\", got \"{}\"",
                            cfg.mcp_launch),
                SourceLoc{std::string(file), 0, 0});
  }
  // The GUI writes string values ("true"): accept them as well.
  if (auto v = t["agents"]["auto_approve"].value<std::string>()) cfg.auto_approve = *v == "true" || *v == "on" || *v == "1";
  get(t, "agents", "review_changes", cfg.review_changes);
  get(t, "agents", "done_needs_change", cfg.done_needs_change);
  // The chat writes them as strings, a person may write true / false (docs/adr/0093).
  for (auto [key, flag] : {std::pair{"tester", &cfg.tester_on}, std::pair{"designer", &cfg.designer_on}}) {
    if (auto b = t["agents"][key].value<bool>()) *flag = *b;
    if (auto v = t["agents"][key].value<std::string>()) *flag = *v == "true" || *v == "on" || *v == "1";
  }
  get(t, "spec", "critic_rounds", cfg.spec.critic_rounds);
  get(t, "spec", "budget_usd", cfg.spec.budget_usd);
  get(t, "spec", "budget_tokens", cfg.spec.budget_tokens);
  get(t, "spec", "slice_tokens", cfg.spec.slice_tokens);
  get(t, "spec", "worker_says", cfg.spec.worker_says);
  get(t, "spec", "find", cfg.spec.find);
  get(t, "spec", "find_from", cfg.spec.find_from);
  get(t, "spec", "min_score", cfg.spec.min_score);
  get(t, "spec", "localize", cfg.spec.localize);
  get(t, "spec", "fog", cfg.spec.fog);
  if (cfg.spec.critic_rounds < 0 || cfg.spec.critic_rounds > 2) {
    return fail("config", fmt::format("[spec] critic_rounds must be 0, 1 or 2, got {}", cfg.spec.critic_rounds), SourceLoc{std::string(file), 0, 0});
  }
  get(t, "evidence", "build_command", cfg.evidence.build_command);
  get(t, "evidence", "list_command", cfg.evidence.list_command);
  get(t, "evidence", "coverage_command", cfg.evidence.coverage_command);
  get(t, "evidence", "home_lines", cfg.evidence.home_lines);
  get(t, "evidence", "mutants", cfg.evidence.mutants);
  get(t, "shop", "library", cfg.shop.library);
  if (const auto folders = t["shop"]["folders"]) {
    cfg.shop.folders.clear();
    if (auto one = folders.value<std::string>()) cfg.shop.folders.push_back(*one);
    if (const auto* all = folders.as_array()) {
      for (const auto& n : *all) {
        if (auto v = n.value<std::string>()) cfg.shop.folders.push_back(*v);
      }
    }
  }
  get(t, "design", "screenshot_command", cfg.design_command);
  get(t, "design", "browser", cfg.design_browser);
  if (auto v = t["agents"]["review_changes"].value<std::string>()) cfg.review_changes = *v == "true" || *v == "on" || *v == "1";
  if (cfg.cache_ttl != "5m" && cfg.cache_ttl != "1h") {
    return fail("config", fmt::format("[cache] ttl must be \"5m\" or \"1h\", got \"{}\"", cfg.cache_ttl),
                SourceLoc{std::string(file), 0, 0});
  }

  if (const auto* prices = t.get_as<toml::table>("prices")) {
    for (const auto& [name, node] : *prices) {
      std::string key(name.str());
      if (const auto* p = node.as_table()) {
        Price& price = cfg.prices[key];
        if (auto v = (*p)["input"].value<double>()) price.input = *v;
        if (auto v = (*p)["output"].value<double>()) price.output = *v;
        if (auto v = (*p)["cache_read"].value<double>()) price.cache_read = *v;
        if (auto v = (*p)["cache_write_5m"].value<double>()) price.cache_write_5m = *v;
        if (auto v = (*p)["cache_write_1h"].value<double>()) price.cache_write_1h = *v;
      } else if (auto v = node.value<double>()) {
        if (key == "cache_write_5m") cfg.cache_write_5m = *v;
        if (key == "cache_write_1h") cfg.cache_write_1h = *v;
        if (key == "cache_read") cfg.cache_read = *v;
      }
    }
  }
  get(t, "hub", "url", cfg.hub_url);
  std::string editor;
  get(t, "gui", "editor_command", editor);
  if (!editor.empty() && editor != base::kOldEditorCommand) cfg.editor_command = editor;  // ADR 0073
  get(t, "gui", "font", cfg.font);
  get(t, "bench", "hidden_tests", cfg.bench_hidden_tests);
  get(t, "bench", "claude_command", cfg.claude_command);
  get(t, "bench", "max_budget_usd", cfg.bench_max_budget_usd);
  get(t, "bench", "max_turns", cfg.bench_max_turns);
  add_named_models(cfg);
  activate_mode(cfg);
  return {};
}

namespace {

// The AIs with a chat of their own, as [blocks] names them (kk::models::mcp_client_kinds has them with all their ways).
constexpr std::array<std::string_view, 10> kClients = {"claude", "agy", "codex", "gemini", "qwen", "opencode", "goose", "cursor", "windsurf", "vscode"};

// A block can have an AI of the user as its own (docs/adr/0131), which needs no section in the file: a name nobody defined is that of a client.
// What was chosen for an agent of Karkas, a model behind an API, is none of them.
void clients_of_blocks(Config& cfg) {
  for (auto it = cfg.block_tiers.begin(); it != cfg.block_tiers.end();) {
    const auto base = it->second.substr(0, it->second.find(':'));
    const auto known = cfg.models.find(base);
    const bool strength = base.empty() || base == "strong" || base == "medium" || base == "cheap" || base == "local" || base == "auto";
    if (known == cfg.models.end() && strength) {
      it = cfg.block_tiers.erase(it);
      continue;
    }
    // An older project may have the model of an agent of Karkas under the name of an AI: [models.gemini] of the API.
    const bool is_client = std::ranges::find(kClients, base) != kClients.end() && (known == cfg.models.end() || known->second.bound_client().empty());
    if (known == cfg.models.end() || is_client) {
      ModelTier t;
      t.provider = "mcp";
      t.mcp_client = base;
      cfg.models.insert_or_assign(base, std::move(t));
      ++it;
      continue;
    }
    it = known->second.bound_client().empty() ? cfg.block_tiers.erase(it) : std::next(it);
  }
  add_named_models(cfg);
}

}  // namespace

Result<Config> load_config(const std::filesystem::path& project_root) {
  Config cfg;
  cfg.mcp_launch = "auto";  // the client of the agents' turns starts by itself unless a file says otherwise (ADR 0075)
  std::vector<std::filesystem::path> files;
  std::filesystem::path user_dir;
#ifdef _WIN32
  user_dir = base::config_home();  // %APPDATA% (docs/adr/0046)
#else
  if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg != nullptr && *xdg != '\0') {
    user_dir = xdg;
  } else if (const char* home = std::getenv("HOME"); home != nullptr) {
    user_dir = std::filesystem::path(home) / ".config";
  }
#endif
  // Lower precedence first: the project file overrides the user file.
  if (!user_dir.empty()) files.push_back(user_dir / "karkas" / "config.toml");
  if (!project_root.empty()) files.push_back(project_root / "karkas.toml");
  for (const auto& f : files) {
    if (!std::filesystem::exists(f)) continue;
    auto text = base::read_file(f);
    if (!text) return std::unexpected(text.error());
    if (auto r = apply_config_text(cfg, *text, f.string()); !r) return std::unexpected(r.error());
    cfg.sources.push_back(f.string());
  }
  if (!own_agents_on()) {  // whatever a file says (docs/adr/0128)
    cfg.agents_mode = "tool";
    activate_mode(cfg);
    clients_of_blocks(cfg);
  }
  return cfg;
}

// --- editing karkas.toml -----------------------------------------------------------------

namespace {

std::vector<std::string> split_lines(std::string_view text) {
  auto lines = base::split(text, '\n', false);
  if (!lines.empty() && lines.back().empty()) lines.pop_back();
  for (auto& l : lines) {
    if (!l.empty() && l.back() == '\r') l.pop_back();
  }
  return lines;
}

bool bare_key(std::string_view k) {
  return !k.empty() && std::all_of(k.begin(), k.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
  });
}

std::string toml_string(std::string_view v) {
  std::string out = "\"";
  for (char c : v) {
    if (c == '"' || c == '\\') out += '\\';
    if (c == '\n') {
      out += "\\n";
      continue;
    }
    out += c;
  }
  return out + "\"";
}

// "[name]" (comments and spaces allowed) → name; "" when the line is not a table header.
std::string header_of(std::string_view line) {
  auto t = base::trim(line);
  if (t.starts_with("[[") || !t.starts_with("[")) return "";
  auto close = t.find(']');
  if (close == std::string_view::npos) return "";
  std::string name;
  for (char c : t.substr(1, close - 1)) {
    if (c != ' ' && c != '\t') name += c;
  }
  return name;
}

// Key of a "key = value" line (bare or quoted); "" otherwise.
std::string key_of(std::string_view line) {
  auto t = base::trim(line);
  if (t.empty() || t.starts_with("#")) return "";
  if (t.starts_with("\"")) {
    auto end = t.find('"', 1);
    return end == std::string_view::npos ? "" : std::string(t.substr(1, end - 1));
  }
  auto eq = t.find('=');
  return eq == std::string_view::npos ? "" : std::string(base::trim(t.substr(0, eq)));
}

}  // namespace

Result<std::string> set_config_value(std::string_view text, std::string_view section, std::string_view key,
                                     const std::optional<std::string>& value) {
  // A key is never written to a file (ADR 0011, ADR 0057); the message does not repeat it.
  if (key == "api_key_env" && value) {
    if (auto why = key_env_problem(*value); !why.empty()) return fail("config", why);
  }
  auto lines = split_lines(text);
  std::string line = value ? fmt::format("{} = {}", bare_key(key) ? std::string(key) : toml_string(key), toml_string(*value)) : "";
  std::size_t start = lines.size();  // first line after the header
  for (std::size_t i = 0; i < lines.size(); ++i) {
    if (header_of(lines[i]) == section) {
      start = i + 1;
      break;
    }
  }
  if (start == lines.size() && (lines.empty() || header_of(lines.back()) != section)) {
    if (value) {
      if (!lines.empty() && !base::trim(lines.back()).empty()) lines.emplace_back("");
      lines.push_back(fmt::format("[{}]", section));
      lines.push_back(line);
    }
  } else {
    std::size_t end = start;
    while (end < lines.size() && header_of(lines[end]).empty()) ++end;
    std::size_t found = end;
    // A new key goes under the line that has it commented out ("# command = ..."), else after the last
    // setting of the section (the closing line of a list too), else right under the header: never after the
    // comments that follow the section, which belong to what comes next (ADR 0082).
    // A commented line counts only in the paragraph of the header or of a setting: an example after an empty
    // line is about something else.
    std::size_t last = start;
    std::optional<std::size_t> commented;
    bool attached = true;
    for (std::size_t i = start; i < end; ++i) {
      if (key_of(lines[i]) == key) found = i;
      const auto t = base::trim(lines[i]);
      if (t.empty()) {
        attached = false;
        continue;
      }
      if (t.starts_with("#")) {
        if (attached && !commented && key_of(t.substr(1)) == key) commented = i + 1;
        continue;
      }
      last = i + 1;
      attached = true;
    }
    if (found < end) {
      if (value) lines[found] = line;
      else lines.erase(lines.begin() + static_cast<long>(found));
    } else if (value) {
      lines.insert(lines.begin() + static_cast<long>(commented.value_or(last)), line);
    }
  }
  std::string out;
  for (const auto& l : lines) out += l + "\n";
  Config probe;
  if (auto r = apply_config_text(probe, out, "karkas.toml"); !r) return std::unexpected(r.error());
  return out;
}

std::string remove_config_section(std::string_view text, std::string_view section) {
  auto lines = split_lines(text);
  std::string out;
  bool skip = false;
  for (const auto& l : lines) {
    auto h = header_of(l);
    if (!h.empty()) skip = h == section;
    if (!skip) out += l + "\n";
  }
  return out;
}

namespace {

VoidResult rewrite(const std::filesystem::path& root, const std::function<Result<std::string>(const std::string&)>& f) {
  auto path = root / "karkas.toml";
  std::string text;
  if (std::filesystem::exists(path)) {
    auto t = base::read_file(path);
    if (!t) return std::unexpected(t.error());
    text = *t;
  }
  auto out = f(text);
  if (!out) return std::unexpected(out.error());
  return base::write_file(path, *out);
}

}  // namespace

VoidResult write_config_value(const std::filesystem::path& project_root, std::string_view section, std::string_view key,
                              const std::optional<std::string>& value) {
  return rewrite(project_root, [&](const std::string& text) { return set_config_value(text, section, key, value); });
}

VoidResult erase_config_section(const std::filesystem::path& project_root, std::string_view section) {
  return rewrite(project_root, [&](const std::string& text) -> Result<std::string> { return remove_config_section(text, section); });
}

Result<std::string> write_mcp_maps(std::string_view text, const ModelMaps& maps) {
  std::string out(text);
  for (const char* sec : {"mcp.roles", "mcp.levels", "mcp.blocks", "mcp.routing"}) out = remove_config_section(out, sec);
  while (out.size() >= 2 && out.ends_with("\n\n")) out.pop_back();
  auto key = [](std::string_view k) { return bare_key(k) ? std::string(k) : toml_string(k); };
  out += "\n# Models of mode \"mcp\" (ADR 0024, ADR 0055).\n[mcp.roles]\n";
  for (const auto& [role, tier] : maps.roles) out += key(role) + " = " + toml_string(tier) + "\n";
  if (!maps.levels.empty()) {
    out += "\n[mcp.levels]\n";
    for (const auto& [level, tier] : maps.levels) out += std::to_string(level) + " = " + toml_string(tier) + "\n";
  }
  if (!maps.block_tiers.empty()) {
    out += "\n[mcp.blocks]\n";
    for (const auto& [block, tier] : maps.block_tiers) out += toml_string(block) + " = " + toml_string(tier) + "\n";
  }
  if (!maps.escalate.empty()) {
    std::vector<std::string> q;
    for (const auto& t : maps.escalate) q.push_back(toml_string(t));
    out += "\n[mcp.routing]\nescalate = [" + base::join(q, ", ") + "]\n";
  }
  Config probe;
  if (auto r = apply_config_text(probe, out, "karkas.toml"); !r) return std::unexpected(r.error());
  return out;
}

}  // namespace kk::project
