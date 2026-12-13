#include "kk/llm/discover.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <set>

#include "kk/core/paths.hpp"
#include "kk/core/platform.hpp"
#include "kk/core/text.hpp"

namespace kk::llm {

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

std::optional<std::string> env_get(const DiscoverOptions& opts, std::string_view name) {
  if (name.empty()) return std::nullopt;
  if (opts.get_env) {
    auto v = opts.get_env(name);
    if (v && !v->empty()) return v;
    return std::nullopt;
  }
  const char* v = std::getenv(std::string(name).c_str());
  if (v != nullptr && *v != '\0') return std::string(v);
  return std::nullopt;
}

std::string exe_find(const DiscoverOptions& opts, const std::string& name) {
  if (name.empty()) return {};
  if (opts.find_exe) {
    auto p = opts.find_exe(name);
    return p;
  }
  auto p = core::find_in_path(name);
  if (p != name && core::is_executable(p)) return p;
  if (name.find_first_of("/\\") != std::string::npos && core::is_executable(name)) return name;
  return {};
}

fs::path home_of(const DiscoverOptions& opts) {
  return opts.home ? *opts.home : core::home_dir();
}

fs::path config_home_of(const DiscoverOptions& opts) {
  return opts.config_home ? *opts.config_home : core::config_home();
}

std::string strip_trailing_slash(std::string s) {
  while (s.size() > 1 && s.back() == '/') s.pop_back();
  return s;
}

std::string karkas_cli_path(const std::function<std::string(const std::string&)>& find_exe) {
  if (find_exe) {
    auto p = find_exe("karkas");
    if (!p.empty()) return p;
  }
  auto self = core::self_executable();
  if (self.stem() == "karkas") return self.string();
  auto found = core::find_in_path("karkas");
  if (found != "karkas" && core::is_executable(found)) return found;
  return "karkas";
}

bool is_embedding_model(std::string_view name) {
  auto low = core::to_lower(std::string(name));
  return core::contains(low, "embed") || core::contains(low, "bge-") || core::contains(low, "rerank") ||
         core::contains(low, "whisper") || core::contains(low, "tts") || core::contains(low, "moderation");
}

// Rough heuristic size in billions of parameters from model tag (e.g. "qwen2.5-coder:32b" -> 32).
int model_param_score(std::string_view name) {
  auto low = core::to_lower(std::string(name));
  int best = 0;
  for (std::size_t i = 0; i < low.size(); ++i) {
    if (!std::isdigit(static_cast<unsigned char>(low[i]))) continue;
    std::size_t j = i;
    int val = 0;
    while (j < low.size() && std::isdigit(static_cast<unsigned char>(low[j]))) {
      val = val * 10 + (low[j] - '0');
      ++j;
    }
    if (j < low.size() && low[j] == 'b' && (j + 1 == low.size() || !std::isalnum(static_cast<unsigned char>(low[j + 1])))) {
      best = std::max(best, val);
    }
    i = j;
  }
  return best;
}

bool is_coder_model(std::string_view name) {
  auto low = core::to_lower(std::string(name));
  return core::contains(low, "coder") || core::contains(low, "code") || core::contains(low, "deepseek") ||
         core::contains(low, "qwen") || core::contains(low, "devstral");
}

std::vector<std::string> parse_ollama_tags(const std::string& body) {
  std::vector<std::string> out;
  auto j = json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("models") || !j["models"].is_array()) return out;
  for (const auto& m : j["models"]) {
    if (m.is_object() && m.contains("name") && m["name"].is_string()) {
      auto name = m["name"].get<std::string>();
      if (!name.empty()) out.push_back(std::move(name));
    }
  }
  return out;
}

std::vector<std::string> parse_openai_models(const std::string& body) {
  std::vector<std::string> out;
  auto j = json::parse(body, nullptr, false);
  if (!j.is_object() || !j.contains("data") || !j["data"].is_array()) return out;
  for (const auto& m : j["data"]) {
    if (m.is_object() && m.contains("id") && m["id"].is_string()) {
      auto id = m["id"].get<std::string>();
      if (!id.empty()) out.push_back(std::move(id));
    }
  }
  return out;
}

std::string normalize_ollama_host(std::string host) {
  host = std::string(core::trim(host));
  if (host.empty()) return "http://127.0.0.1:11434";
  if (!host.starts_with("http://") && !host.starts_with("https://")) host = "http://" + host;
  host = strip_trailing_slash(host);
  if (host.ends_with("/v1")) host.resize(host.size() - 3);
  return host;
}

std::string toml_quote(std::string_view v) {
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

// Inserts or updates a model price line under [prices] without disturbing existing entries.
std::string upsert_price(std::string_view toml_text, const std::string& model, const PresetTier& p) {
  if (model.empty() || (p.input_price <= 0.0 && p.output_price <= 0.0)) return std::string(toml_text);
  std::string entry = fmt::format("{} = {{ input = {:.4g}, output = {:.4g}{} }}", toml_quote(model), p.input_price, p.output_price,
                                  p.cache_read >= 0.0 ? fmt::format(", cache_read = {:.4g}", p.cache_read) : "");
  auto lines = core::split(toml_text, '\n', false);
  if (!lines.empty() && lines.back().empty()) lines.pop_back();
  std::size_t prices_start = lines.size();
  for (std::size_t i = 0; i < lines.size(); ++i) {
    auto t = core::trim(lines[i]);
    if (t.starts_with("[prices]") && !t.starts_with("[[")) {
      prices_start = i + 1;
      break;
    }
  }
  std::string key_prefix = toml_quote(model);
  if (prices_start == lines.size() && (lines.empty() || !core::trim(lines.back()).starts_with("[prices]"))) {
    if (!lines.empty() && !core::trim(lines.back()).empty()) lines.emplace_back("");
    lines.emplace_back("[prices]");
    lines.push_back(entry);
  } else {
    std::size_t end = prices_start;
    while (end < lines.size()) {
      auto t = core::trim(lines[end]);
      if (t.starts_with("[") && !t.starts_with("[[")) break;
      ++end;
    }
    for (std::size_t i = prices_start; i < end; ++i) {
      auto t = core::trim(lines[i]);
      if (t.starts_with(key_prefix) && t.find('=') != std::string_view::npos) {
        return std::string(toml_text);  // user already has a price for this model: keep it
      }
    }
    lines.insert(lines.begin() + static_cast<long>(prices_start), entry);
  }
  std::string out;
  for (const auto& l : lines) out += l + "\n";
  return out;
}

bool json_has_karkas_server(const fs::path& file, std::string_view top_key) {
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return false;
  auto text = core::read_file(file);
  if (!text) return false;
  auto j = json::parse(*text, nullptr, false);
  if (!j.is_object() || !j.contains(std::string(top_key)) || !j[std::string(top_key)].is_object()) return false;
  return j[std::string(top_key)].contains("karkas");
}

bool toml_has_karkas_mcp(const fs::path& file) {
  std::error_code ec;
  if (!fs::is_regular_file(file, ec)) return false;
  auto text = core::read_file(file);
  if (!text) return false;
  return core::contains(*text, "[mcp_servers.karkas]");
}

kk::VoidResult merge_json_mcp_entry(const fs::path& file, std::string_view top_key, const json& server_obj) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  json root = json::object();
  if (fs::is_regular_file(file, ec)) {
    auto text = core::read_file(file);
    if (!text) return std::unexpected(text.error());
    if (!core::trim(*text).empty()) {
      auto parsed = json::parse(*text, nullptr, false);
      if (!parsed.is_object()) {
        return kk::fail("mcp", fmt::format("{} is not a valid JSON object; edit it by hand", file.string()));
      }
      root = std::move(parsed);
    }
  }
  std::string key(top_key);
  if (!root.contains(key) || !root[key].is_object()) root[key] = json::object();
  root[key]["karkas"] = server_obj;
  return core::write_file(file, root.dump(2) + "\n");
}

kk::VoidResult merge_codex_toml_mcp(const fs::path& file, const std::string& karkas_bin, const fs::path& project_root) {
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  std::string text;
  if (fs::is_regular_file(file, ec)) {
    auto r = core::read_file(file);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  // Remove existing [mcp_servers.karkas] section if present, then append cleanly.
  text = core::remove_config_section(text, "mcp_servers.karkas");
  while (text.size() >= 2 && text.ends_with("\n\n")) text.pop_back();
  if (!text.empty() && !text.ends_with('\n')) text += '\n';
  if (!text.empty()) text += '\n';
  text += "[mcp_servers.karkas]\n";
  text += "command = " + toml_quote(karkas_bin) + "\n";
  text += fmt::format("args = [\"--project\", {}, \"mcp\"]\n", toml_quote(project_root.string()));
  return core::write_file(file, text);
}

}  // namespace

const std::vector<ProviderPreset>& provider_presets() {
  static const std::vector<ProviderPreset> kPresets = {
      // Cloud providers
      {
          "deepseek",
          "DeepSeek",
          "openai_compat",
          "https://api.deepseek.com/v1",
          "DEEPSEEK_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"deepseek-reasoner", 0.55, 2.19, 0.14},
          {"deepseek-chat", 0.27, 1.10, 0.07},
          {"deepseek-chat", 0.27, 1.10, 0.07},
          {"deepseek-reasoner", "deepseek-chat"},
      },
      {
          "openai",
          "OpenAI",
          "openai_compat",
          "https://api.openai.com/v1",
          "OPENAI_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"gpt-5", 1.25, 10.0, 0.125},
          {"gpt-5-mini", 0.25, 2.0, 0.025},
          {"gpt-5-nano", 0.05, 0.40, 0.005},
          {"gpt-5", "gpt-5-mini", "gpt-5-nano", "o3", "o4-mini", "gpt-4.1", "gpt-4.1-mini"},
      },
      {
          "anthropic",
          "Anthropic (Claude)",
          "anthropic",
          "",
          "ANTHROPIC_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"claude-opus-5-5", 4.0, 20.0, 0.20},
          {"claude-sonnet-5-5", 2.0, 10.0, 0.10},
          {"claude-haiku-5-5", 0.10, 0.50, -1.0},
          {"claude-opus-5-5", "claude-sonnet-5-5", "claude-haiku-5-5", "claude-fable-5-1"},
      },
      {
          "gemini",
          "Google Gemini",
          "openai_compat",
          "https://generativelanguage.googleapis.com/v1beta/openai",
          "GEMINI_API_KEY",
          {"GOOGLE_API_KEY"},
          false,
          "",
          "",
          "",
          {"gemini-2.5-pro", 1.25, 10.0, 0.31},
          {"gemini-2.5-flash", 0.15, 0.60, 0.0375},
          {"gemini-2.5-flash-lite", 0.075, 0.30, -1.0},
          {"gemini-2.5-pro", "gemini-2.5-flash", "gemini-2.5-flash-lite"},
      },
      {
          "openrouter",
          "OpenRouter",
          "openai_compat",
          "https://openrouter.ai/api/v1",
          "OPENROUTER_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"anthropic/claude-sonnet-4", 3.0, 15.0, -1.0},
          {"deepseek/deepseek-chat-v3-0324", 0.30, 0.88, -1.0},
          {"google/gemini-2.5-flash", 0.15, 0.60, -1.0},
          {"anthropic/claude-sonnet-4", "openai/gpt-5", "deepseek/deepseek-chat-v3-0324", "google/gemini-2.5-pro",
           "google/gemini-2.5-flash", "qwen/qwen3-coder"},
      },
      {
          "groq",
          "Groq",
          "openai_compat",
          "https://api.groq.com/openai/v1",
          "GROQ_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"llama-3.3-70b-versatile", 0.59, 0.79, -1.0},
          {"qwen-qwq-32b", 0.29, 0.39, -1.0},
          {"llama-3.1-8b-instant", 0.05, 0.08, -1.0},
          {"llama-3.3-70b-versatile", "qwen-qwq-32b", "llama-3.1-8b-instant"},
      },
      {
          "mistral",
          "Mistral",
          "openai_compat",
          "https://api.mistral.ai/v1",
          "MISTRAL_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"mistral-large-latest", 2.0, 6.0, -1.0},
          {"codestral-latest", 0.30, 0.90, -1.0},
          {"mistral-small-latest", 0.10, 0.30, -1.0},
          {"mistral-large-latest", "codestral-latest", "devstral-small-latest", "mistral-small-latest"},
      },
      {
          "xai",
          "xAI (Grok)",
          "openai_compat",
          "https://api.x.ai/v1",
          "XAI_API_KEY",
          {},
          false,
          "",
          "",
          "",
          {"grok-3", 3.0, 15.0, -1.0},
          {"grok-3-mini", 0.30, 0.50, -1.0},
          {"grok-3-mini", 0.30, 0.50, -1.0},
          {"grok-3", "grok-3-mini"},
      },
      // Local servers (free, no key required)
      {
          "ollama",
          "Ollama (local)",
          "openai_compat",
          "http://127.0.0.1:11434/v1",
          "",
          {},
          true,
          "http://127.0.0.1:11434/api/tags",
          "ollama",
          "ollama",
          {"qwen3-coder", 0, 0, -1},
          {"qwen3-coder", 0, 0, -1},
          {"qwen3-coder", 0, 0, -1},
          {"qwen3-coder", "qwen2.5-coder:14b", "deepseek-r1:14b", "llama3.3"},
      },
      {
          "lmstudio",
          "LM Studio (local)",
          "openai_compat",
          "http://127.0.0.1:1234/v1",
          "",
          {},
          true,
          "http://127.0.0.1:1234/v1/models",
          "openai",
          "lms",
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {},
      },
      {
          "llamacpp",
          "llama.cpp server (local)",
          "openai_compat",
          "http://127.0.0.1:8080/v1",
          "",
          {},
          true,
          "http://127.0.0.1:8080/v1/models",
          "openai",
          "llama-server",
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {},
      },
      {
          "vllm",
          "vLLM (local)",
          "openai_compat",
          "http://127.0.0.1:8000/v1",
          "",
          {},
          true,
          "http://127.0.0.1:8000/v1/models",
          "openai",
          "vllm",
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {},
      },
      {
          "jan",
          "Jan (local)",
          "openai_compat",
          "http://127.0.0.1:1337/v1",
          "",
          {},
          true,
          "http://127.0.0.1:1337/v1/models",
          "openai",
          "",
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {"local-model", 0, 0, -1},
          {},
      },
  };
  return kPresets;
}

const ProviderPreset* find_provider_preset(std::string_view id) {
  for (const auto& p : provider_presets()) {
    if (p.id == id) return &p;
  }
  return nullptr;
}

bool is_local_url(std::string_view base_url) {
  if (base_url.empty()) return false;
  auto low = core::to_lower(std::string(base_url));
  auto scheme = low.find("://");
  std::string_view host = scheme == std::string::npos ? std::string_view(low) : std::string_view(low).substr(scheme + 3);
  auto slash = host.find('/');
  if (slash != std::string_view::npos) host = host.substr(0, slash);
  // Strip port (handle [::1]:port).
  if (host.starts_with("[")) {
    auto close = host.find(']');
    if (close != std::string_view::npos) host = host.substr(1, close - 1);
  } else if (auto colon = host.find(':'); colon != std::string_view::npos) {
    host = host.substr(0, colon);
  }
  return host == "localhost" || host == "127.0.0.1" || host == "::1" || host == "0.0.0.0" || host.ends_with(".local");
}

TierPick pick_local_tiers(const std::vector<std::string>& models, const std::string& fallback) {
  std::vector<std::string> chat;
  for (const auto& m : models) {
    if (!is_embedding_model(m)) chat.push_back(m);
  }
  if (chat.empty()) chat = models;
  if (chat.empty()) return {fallback, fallback, fallback};
  // Sort a copy by preference: coding models and larger parameter counts toward the front.
  std::vector<std::string> ranked = chat;
  std::stable_sort(ranked.begin(), ranked.end(), [](const std::string& a, const std::string& b) {
    int sa = model_param_score(a);
    int sb = model_param_score(b);
    bool ca = is_coder_model(a);
    bool cb = is_coder_model(b);
    if (ca != cb) return ca;
    if (sa != sb) return sa > sb;
    return false;
  });
  TierPick pick;
  pick.strong = ranked.front();
  pick.medium = ranked.size() > 1 ? ranked[ranked.size() / 2] : ranked.front();
  pick.cheap = ranked.back();
  return pick;
}

kk::Result<std::vector<std::string>> fetch_models(std::string_view base_url, std::string_view api_key_env,
                                                  IHttpTransport& http, int timeout_ms,
                                                  const std::function<std::optional<std::string>(std::string_view)>& get_env) {
  if (base_url.empty()) return kk::fail("http", "empty base_url");
  std::string base = strip_trailing_slash(std::string(base_url));
  bool looks_ollama = core::contains(base, ":11434");
  std::vector<std::pair<std::string, std::string>> headers;
  if (!api_key_env.empty()) {
    std::optional<std::string> key;
    if (get_env) {
      key = get_env(api_key_env);
    } else if (const char* v = std::getenv(std::string(api_key_env).c_str()); v != nullptr && *v != '\0') {
      key = v;
    }
    if (key && !key->empty()) headers.emplace_back("authorization", "Bearer " + *key);
  }

  // Try Ollama /api/tags first when hitting port 11434.
  if (looks_ollama) {
    std::string root = base.ends_with("/v1") ? base.substr(0, base.size() - 3) : base;
    HttpRequest req;
    req.url = root + "/api/tags";
    req.timeout_ms = timeout_ms;
    req.headers = headers;
    auto r = http.get(req);
    if (r && r->status == 200) return parse_ollama_tags(r->body);
  }

  // OpenAI-compatible GET /models (base_url usually already ends with /v1).
  HttpRequest req;
  req.url = base + "/models";
  req.timeout_ms = timeout_ms;
  req.headers = headers;
  auto r = http.get(req);
  if (!r) return std::unexpected(r.error());
  if (r->status != 200) return kk::fail("http", fmt::format("HTTP {} from {}", r->status, req.url));
  return parse_openai_models(r->body);
}

const DiscoveredApi* DiscoveryResult::best_api() const {
  // Prefer a ready cloud provider first (user explicitly configured an API key), then a running local server.
  for (const auto& a : apis) {
    if (a.ready && !a.local) return &a;
  }
  for (const auto& a : apis) {
    if (a.ready && a.local) return &a;
  }
  return nullptr;
}

const DiscoveredApi* DiscoveryResult::find_api(std::string_view preset_id) const {
  for (const auto& a : apis) {
    if (a.preset_id == preset_id) return &a;
  }
  return nullptr;
}

const DiscoveredClient* DiscoveryResult::find_client(std::string_view client_id) const {
  for (const auto& c : clients) {
    if (c.id == client_id) return &c;
  }
  return nullptr;
}

bool DiscoveryResult::has_claude_code() const {
  const auto* c = find_client("claude");
  return c != nullptr && c->found;
}

bool DiscoveryResult::any_ready() const {
  if (best_api() != nullptr) return true;
  for (const auto& c : clients) {
    if (c.found && c.id != "generic") return true;
  }
  return false;
}

DiscoveryResult discover(const DiscoverOptions& opts) {
  DiscoveryResult res;
  std::unique_ptr<CurlTransport> owned_http;
  IHttpTransport* http = opts.http;
  if (opts.probe_local && http == nullptr) {
    owned_http = std::make_unique<CurlTransport>();
    http = owned_http.get();
  }
  const fs::path home = home_of(opts);
  const fs::path cfg_home = config_home_of(opts);
  std::error_code ec;

  // 1. API providers (cloud env vars + local servers).
  for (const auto& p : provider_presets()) {
    DiscoveredApi d;
    d.preset_id = p.id;
    d.name = p.name;
    d.provider = p.provider;
    d.base_url = p.base_url;
    d.api_key_env = p.api_key_env;
    d.local = p.local;
    d.default_strong = p.strong.model;
    d.default_medium = p.medium.model;
    d.default_cheap = p.cheap.model;
    d.models = p.suggested_models;

    if (!p.local) {
      std::string matched_env;
      if (env_get(opts, p.api_key_env)) {
        matched_env = p.api_key_env;
      } else {
        for (const auto& alt : p.alt_key_envs) {
          if (env_get(opts, alt)) {
            matched_env = alt;
            break;
          }
        }
      }
      if (!matched_env.empty()) {
        d.api_key_env = matched_env;
        d.ready = true;
        d.installed = true;
        d.status = matched_env + " is set";
      } else {
        d.status = p.api_key_env + " not set";
      }
      res.apis.push_back(std::move(d));
      continue;
    }

    // Local server.
    std::string probe_url = p.probe_url;
    if (p.id == "ollama") {
      if (auto oh = env_get(opts, "OLLAMA_HOST")) {
        auto norm = normalize_ollama_host(*oh);
        d.base_url = norm + "/v1";
        probe_url = norm + "/api/tags";
      }
    }
    bool bin_found = !p.binary.empty() && !exe_find(opts, p.binary).empty();
    bool dir_found = false;
    if (p.id == "ollama") dir_found = fs::is_directory(home / ".ollama", ec);
    if (p.id == "lmstudio") {
      dir_found = fs::is_directory(home / ".lmstudio", ec) || fs::is_directory(home / ".cache" / "lm-studio", ec);
    }
    if (p.id == "jan") dir_found = fs::is_directory(home / "jan", ec) || fs::is_directory(cfg_home / "Jan", ec);
    d.installed = bin_found || dir_found;

    if (opts.probe_local && http != nullptr && !probe_url.empty()) {
      HttpRequest req;
      req.url = probe_url;
      req.timeout_ms = opts.probe_timeout_ms;
      auto r = http->get(req);
      if (r && r->status == 200) {
        auto live = p.probe_kind == "ollama" ? parse_ollama_tags(r->body) : parse_openai_models(r->body);
        d.ready = true;
        d.installed = true;
        if (!live.empty()) {
          d.models = live;
          auto pick = pick_local_tiers(live, p.strong.model);
          d.default_strong = pick.strong;
          d.default_medium = pick.medium;
          d.default_cheap = pick.cheap;
          d.status = fmt::format("running ({} model{})", live.size(), live.size() == 1 ? "" : "s");
        } else {
          d.status = "running (no models loaded yet)";
        }
      }
    }
    if (!d.ready) {
      d.status = d.installed ? "installed (server not running)" : "not running";
    }
    res.apis.push_back(std::move(d));
  }

  // Sort APIs: ready first (cloud keys, then running local), then installed local, then others.
  std::stable_sort(res.apis.begin(), res.apis.end(), [](const DiscoveredApi& a, const DiscoveredApi& b) {
    auto rank = [](const DiscoveredApi& x) {
      if (x.ready && !x.local) return 0;
      if (x.ready && x.local) return 1;
      if (x.installed) return 2;
      return 3;
    };
    return rank(a) < rank(b);
  });

  // 2. MCP clients.
  const fs::path proj = opts.project_root;
  const std::string kbin = karkas_cli_path(opts.find_exe);
  const std::string proj_arg = proj.empty() ? "$PWD" : proj.string();

  auto add_client = [&](DiscoveredClient c, const std::vector<std::string>& bins, const std::vector<fs::path>& dirs,
                        std::string_view json_top_key, bool is_toml = false) {
    for (const auto& b : bins) {
      auto resolved = exe_find(opts, b);
      if (!resolved.empty()) {
        c.binary = resolved;
        c.found = true;
        break;
      }
    }
    if (!c.found) {
      for (const auto& dir : dirs) {
        if (fs::exists(dir, ec)) {
          c.found = true;
          c.status = dir.string();
          break;
        }
      }
    }
    if (c.found && !c.binary.empty()) c.status = c.binary;
    if (!c.found && c.status.empty()) c.status = "not found";
    if (!c.config_path.empty()) {
      c.connected = is_toml ? toml_has_karkas_mcp(c.config_path) : json_has_karkas_server(c.config_path, json_top_key);
    }
    res.clients.push_back(std::move(c));
  };

  {
    DiscoveredClient c;
    c.id = "claude";
    c.name = "Claude Code";
    c.config_path = proj.empty() ? fs::path(".mcp.json") : proj / ".mcp.json";
    c.can_launch = true;
    c.launch_mode = "claude";
    c.manual_hint = fmt::format("claude mcp add karkas -- {} --project \"{}\" mcp", kbin, proj_arg);
    add_client(std::move(c), {"claude"}, {home / ".claude"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "agy";
    c.name = "Antigravity";
    c.config_path = home / ".gemini" / "config" / "mcp_config.json";
    c.manual_hint = "Add karkas to ~/.gemini/config/mcp_config.json";
    add_client(std::move(c), {"agy"}, {home / ".gemini" / "antigravity", home / ".gemini" / "antigravity-cli"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "codex";
    c.name = "OpenAI Codex CLI";
    c.config_path = proj.empty() ? fs::path(".codex/config.toml") : proj / ".codex" / "config.toml";
    c.can_launch = true;
    c.launch_experimental = true;
    c.launch_mode = "codex";
    c.manual_hint = fmt::format("codex mcp add karkas -- {} --project \"{}\" mcp", kbin, proj_arg);
    add_client(std::move(c), {"codex"}, {home / ".codex"}, "", true);
  }
  {
    DiscoveredClient c;
    c.id = "gemini";
    c.name = "Gemini CLI";
    c.config_path = proj.empty() ? fs::path(".gemini/settings.json") : proj / ".gemini" / "settings.json";
    c.can_launch = true;
    c.launch_experimental = true;
    c.launch_mode = "gemini";
    c.manual_hint = fmt::format("gemini mcp add karkas {} --project \"{}\" mcp", kbin, proj_arg);
    add_client(std::move(c), {"gemini"}, {home / ".gemini" / "settings.json"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "cursor";
    c.name = "Cursor";
    c.config_path = proj.empty() ? fs::path(".cursor/mcp.json") : proj / ".cursor" / "mcp.json";
    c.manual_hint = "Write .cursor/mcp.json in the project root";
    add_client(std::move(c), {"cursor", "cursor-agent"}, {home / ".cursor"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "windsurf";
    c.name = "Windsurf";
    c.config_path = home / ".codeium" / "windsurf" / "mcp_config.json";
    c.manual_hint = "Add karkas to ~/.codeium/windsurf/mcp_config.json";
    add_client(std::move(c), {"windsurf"}, {home / ".codeium" / "windsurf"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "vscode";
    c.name = "VS Code (MCP / Copilot)";
    c.config_path = proj.empty() ? fs::path(".vscode/mcp.json") : proj / ".vscode" / "mcp.json";
    c.manual_hint = "Write .vscode/mcp.json in the project root";
    add_client(std::move(c), {"code", "code-insiders", "codium"}, {cfg_home / "Code", cfg_home / "VSCodium"}, "servers");
  }
  {
    DiscoveredClient c;
    c.id = "opencode";
    c.name = "OpenCode";
    c.config_path = proj.empty() ? fs::path("opencode.json") : proj / "opencode.json";
    c.manual_hint = "Write opencode.json in the project root";
    add_client(std::move(c), {"opencode"}, {cfg_home / "opencode"}, "mcp");
  }
  {
    DiscoveredClient c;
    c.id = "qwen";
    c.name = "Qwen Code";
    c.config_path = proj.empty() ? fs::path(".qwen/settings.json") : proj / ".qwen" / "settings.json";
    c.manual_hint = "Write .qwen/settings.json in the project root";
    add_client(std::move(c), {"qwen"}, {home / ".qwen"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "goose";
    c.name = "Goose";
    c.config_path = proj.empty() ? fs::path(".mcp.json") : proj / ".mcp.json";
    c.manual_hint = fmt::format("Run `goose configure` and add stdio server: {} --project \"{}\" mcp", kbin, proj_arg);
    add_client(std::move(c), {"goose"}, {cfg_home / "goose"}, "mcpServers");
  }
  {
    DiscoveredClient c;
    c.id = "generic";
    c.name = "Any MCP client (.mcp.json)";
    c.config_path = proj.empty() ? fs::path(".mcp.json") : proj / ".mcp.json";
    c.found = false;
    c.connected = !proj.empty() && json_has_karkas_server(c.config_path, "mcpServers");
    c.status = "standard .mcp.json";
    c.manual_hint = fmt::format("{} --project \"{}\" mcp", kbin, proj_arg);
    res.clients.push_back(std::move(c));
  }

  // Sort clients: found first, keeping generic last.
  std::stable_sort(res.clients.begin(), res.clients.end(), [](const DiscoveredClient& a, const DiscoveredClient& b) {
    auto rank = [](const DiscoveredClient& x) {
      if (x.id == "generic") return 2;
      return x.found ? 0 : 1;
    };
    return rank(a) < rank(b);
  });

  return res;
}

std::optional<DiscoveredApi> api_from_preset(std::string_view preset_id) {
  const auto* p = find_provider_preset(preset_id);
  if (p == nullptr) return std::nullopt;
  DiscoveredApi d;
  d.preset_id = p->id;
  d.name = p->name;
  d.provider = p->provider;
  d.base_url = p->base_url;
  d.api_key_env = p->api_key_env;
  d.local = p->local;
  d.default_strong = p->strong.model;
  d.default_medium = p->medium.model;
  d.default_cheap = p->cheap.model;
  d.models = p->suggested_models;
  return d;
}

kk::Result<std::string> apply_api_preset(const fs::path& project_root, const DiscoveredApi& api, const std::string& strong_model,
                                         const std::string& medium_model, const std::string& cheap_model) {
  std::string m_strong = !strong_model.empty() ? strong_model : api.default_strong;
  std::string m_medium = !medium_model.empty() ? medium_model : (!api.default_medium.empty() ? api.default_medium : m_strong);
  std::string m_cheap = !cheap_model.empty() ? cheap_model : (!api.default_cheap.empty() ? api.default_cheap : m_medium);
  if (m_strong.empty()) return kk::fail("config", fmt::format("preset '{}' has no model name; specify a model", api.preset_id));

  fs::path toml_path = project_root / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = core::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }

  auto set_val = [&](std::string_view sec, std::string_view key, const std::optional<std::string>& val) -> kk::VoidResult {
    auto r = core::set_config_value(text, sec, key, val);
    if (!r) return std::unexpected(r.error());
    text = std::move(*r);
    return {};
  };

  auto opt_nonempty = [](const std::string& s) -> std::optional<std::string> {
    return s.empty() ? std::nullopt : std::optional<std::string>(s);
  };

  const std::array<std::pair<const char*, std::string>, 3> tiers = {{{"models.strong", m_strong}, {"models.medium", m_medium}, {"models.cheap", m_cheap}}};
  for (const auto& [sec, model] : tiers) {
    if (auto r = set_val(sec, "provider", api.provider); !r) return std::unexpected(r.error());
    if (auto r = set_val(sec, "model", model); !r) return std::unexpected(r.error());
    if (auto r = set_val(sec, "base_url", opt_nonempty(api.base_url)); !r) return std::unexpected(r.error());
    // Store api_key_env when non-empty and different from provider default (or explicit for clarity on openai_compat).
    std::string def_env = api.provider == "openai_compat" ? "OPENAI_API_KEY" : "ANTHROPIC_API_KEY";
    std::optional<std::string> env_opt =
        (!api.api_key_env.empty() && api.api_key_env != def_env) ? std::optional<std::string>(api.api_key_env) : std::nullopt;
    if (auto r = set_val(sec, "api_key_env", env_opt); !r) return std::unexpected(r.error());
  }

  // Write known prices for cloud presets so `karkas cost` and `metrics::check_price` work immediately.
  if (const auto* preset = find_provider_preset(api.preset_id); preset != nullptr && !preset->local) {
    std::set<std::string> added;
    for (const auto& pt : {preset->strong, preset->medium, preset->cheap}) {
      if (!pt.model.empty() && added.insert(pt.model).second) {
        text = upsert_price(text, pt.model, pt);
      }
    }
  }

  if (auto r = set_val("agents", "mode", std::string("api")); !r) return std::unexpected(r.error());

  core::Config probe;
  if (auto r = core::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());
  if (auto r = core::write_file(toml_path, text); !r) return std::unexpected(r.error());
  return fmt::format("configured {} ({} / {} / {}) in {}", api.name, m_strong, m_medium, m_cheap, toml_path.string());
}

kk::Result<std::string> add_api_tier(const fs::path& project_root, const std::string& tier_name, const DiscoveredApi& api,
                                     const std::string& model) {
  if (tier_name.empty()) return kk::fail("config", "tier name is required");
  std::string mdl = !model.empty() ? model : api.default_strong;
  if (mdl.empty()) return kk::fail("config", fmt::format("preset '{}' has no model name; specify a model", api.preset_id));

  fs::path toml_path = project_root / "karkas.toml";
  std::string text;
  if (fs::exists(toml_path)) {
    auto r = core::read_file(toml_path);
    if (!r) return std::unexpected(r.error());
    text = *r;
  }
  auto set_val = [&](std::string_view sec, std::string_view key, const std::optional<std::string>& val) -> kk::VoidResult {
    auto r = core::set_config_value(text, sec, key, val);
    if (!r) return std::unexpected(r.error());
    text = std::move(*r);
    return {};
  };
  auto opt_nonempty = [](const std::string& s) -> std::optional<std::string> {
    return s.empty() ? std::nullopt : std::optional<std::string>(s);
  };
  std::string sec = "models." + tier_name;
  if (auto r = set_val(sec, "provider", api.provider); !r) return std::unexpected(r.error());
  if (auto r = set_val(sec, "model", mdl); !r) return std::unexpected(r.error());
  if (auto r = set_val(sec, "base_url", opt_nonempty(api.base_url)); !r) return std::unexpected(r.error());
  std::string def_env = api.provider == "openai_compat" ? "OPENAI_API_KEY" : "ANTHROPIC_API_KEY";
  std::optional<std::string> env_opt =
      (!api.api_key_env.empty() && api.api_key_env != def_env) ? std::optional<std::string>(api.api_key_env) : std::nullopt;
  if (auto r = set_val(sec, "api_key_env", env_opt); !r) return std::unexpected(r.error());
  if (auto r = set_val(sec, "client", std::nullopt); !r) return std::unexpected(r.error());

  if (const auto* preset = find_provider_preset(api.preset_id); preset != nullptr && !preset->local) {
    for (const auto& pt : {preset->strong, preset->medium, preset->cheap}) {
      if (pt.model == mdl) {
        text = upsert_price(text, pt.model, pt);
        break;
      }
    }
  }
  core::Config probe;
  if (auto r = core::apply_config_text(probe, text, toml_path.string()); !r) return std::unexpected(r.error());
  if (auto r = core::write_file(toml_path, text); !r) return std::unexpected(r.error());
  return fmt::format("added [models.{}] ({}: {}) in {}", tier_name, api.name, mdl, toml_path.string());
}

std::string generic_mcp_snippet(const fs::path& project_root, const std::function<std::string(const std::string&)>& find_exe) {
  std::string kbin = karkas_cli_path(find_exe);
  json j = {{"mcpServers", {{"karkas", {{"command", kbin}, {"args", {"--project", project_root.string(), "mcp"}}}}}}};
  return j.dump(2) + "\n";
}

kk::Result<McpConnectResult> connect_mcp_client(const fs::path& project_root, std::string_view client_id, const DiscoverOptions& env,
                                                bool switch_mode) {
  if (project_root.empty()) return kk::fail("mcp", "no project directory specified");
  const fs::path root = core::normalize(project_root);
  const fs::path home = home_of(env);
  const std::string kbin = karkas_cli_path(env.find_exe);

  McpConnectResult out;
  std::string client_label;
  json stdio_entry = {{"type", "stdio"}, {"command", kbin}, {"args", {"--project", root.string(), "mcp"}}};
  json simple_entry = {{"command", kbin}, {"args", {"--project", root.string(), "mcp"}}};

  if (client_id == "claude") {
    client_label = "Claude Code";
    out.config_file = root / ".mcp.json";
    if (auto r = merge_json_mcp_entry(out.config_file, "mcpServers", stdio_entry); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Registered Karkas MCP server for Claude Code in {}", out.config_file.string());
    out.next_step = "Open Claude Code in this project and approve the karkas MCP server, then say: \"serve the karkas agents\" "
                    "(or set [agents] launch = \"claude\" for automatic headless sessions).";
  } else if (client_id == "agy") {
    client_label = "Antigravity";
    out.config_file = home / ".gemini" / "config" / "mcp_config.json";
    if (auto r = merge_json_mcp_entry(out.config_file, "mcpServers", simple_entry); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Registered Karkas MCP server for Antigravity in {}", out.config_file.string());
    out.next_step = "Restart or reload Antigravity so it picks up the karkas MCP server, then ask it to serve Karkas agents "
                    "(kk_agent_next / kk_agent_act).";
  } else if (client_id == "cursor") {
    client_label = "Cursor";
    out.config_file = root / ".cursor" / "mcp.json";
    if (auto r = merge_json_mcp_entry(out.config_file, "mcpServers", simple_entry); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Registered Karkas MCP server for Cursor in {}", out.config_file.string());
    out.next_step = "Open this project in Cursor, enable the karkas MCP server in Cursor Settings -> MCP, then ask the agent to "
                    "serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (client_id == "windsurf") {
    client_label = "Windsurf";
    out.config_file = home / ".codeium" / "windsurf" / "mcp_config.json";
    if (auto r = merge_json_mcp_entry(out.config_file, "mcpServers", simple_entry); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Registered Karkas MCP server for Windsurf in {}", out.config_file.string());
    out.next_step = "Refresh MCP servers in Windsurf, then ask Cascade to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (client_id == "vscode") {
    client_label = "VS Code";
    out.config_file = root / ".vscode" / "mcp.json";
    if (auto r = merge_json_mcp_entry(out.config_file, "servers", stdio_entry); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Registered Karkas MCP server for VS Code in {}", out.config_file.string());
    out.next_step = "Open this project in VS Code (Agent mode), start the karkas server from .vscode/mcp.json, then ask Copilot "
                    "to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (client_id == "gemini") {
    client_label = "Gemini CLI";
    out.config_file = root / ".gemini" / "settings.json";
    if (auto r = merge_json_mcp_entry(out.config_file, "mcpServers", simple_entry); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Registered Karkas MCP server for Gemini CLI in {}", out.config_file.string());
    out.next_step = "Start `gemini` in this project and ask it to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (client_id == "codex") {
    client_label = "Codex CLI";
    out.config_file = root / ".codex" / "config.toml";
    if (auto r = merge_codex_toml_mcp(out.config_file, kbin, root); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Registered Karkas MCP server for Codex CLI in {}", out.config_file.string());
    out.next_step = "Start `codex` in this project (or run `codex mcp add karkas -- karkas --project . mcp`) and ask it to serve "
                    "Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (client_id == "opencode") {
    client_label = "OpenCode";
    out.config_file = root / "opencode.json";
    json oc_entry = {{"type", "local"}, {"command", {kbin, "--project", root.string(), "mcp"}}, {"enabled", true}};
    if (auto r = merge_json_mcp_entry(out.config_file, "mcp", oc_entry); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Registered Karkas MCP server for OpenCode in {}", out.config_file.string());
    out.next_step = "Start `opencode` in this project and ask it to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (client_id == "qwen") {
    client_label = "Qwen Code";
    out.config_file = root / ".qwen" / "settings.json";
    if (auto r = merge_json_mcp_entry(out.config_file, "mcpServers", simple_entry); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Registered Karkas MCP server for Qwen Code in {}", out.config_file.string());
    out.next_step = "Start `qwen` in this project and ask it to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else if (client_id == "goose" || client_id == "generic") {
    client_label = client_id == "goose" ? "Goose" : "MCP client";
    out.config_file = root / ".mcp.json";
    if (auto r = merge_json_mcp_entry(out.config_file, "mcpServers", stdio_entry); !r) return std::unexpected(r.error());
    out.summary = fmt::format("Wrote standard MCP config to {}", out.config_file.string());
    out.next_step = "Point your MCP client at .mcp.json (or configure command `" + kbin + " --project " + root.string() +
                    " mcp`), then ask it to serve Karkas turns (kk_agent_next / kk_agent_act).";
  } else {
    return kk::fail("mcp", fmt::format("unknown MCP client '{}' (supported: claude, agy, codex, gemini, cursor, windsurf, "
                                       "vscode, opencode, qwen, goose, generic)",
                                       client_id));
  }

  // Register a selectable MCP tier [models.mcp_<client>] so users can assign it to any level, block, or role (ADR 0055).
  out.tier_name = "mcp_" + std::string(client_id);
  std::string sec = "models." + out.tier_name;
  if (auto r = core::write_config_value(root, sec, "provider", std::string("mcp")); !r) return std::unexpected(r.error());
  if (auto r = core::write_config_value(root, sec, "model", client_label); !r) return std::unexpected(r.error());
  if (auto r = core::write_config_value(root, sec, "client", std::string(client_id)); !r) return std::unexpected(r.error());

  if (switch_mode) {
    if (auto r = core::write_config_value(root, "agents", "mode", std::string("mcp")); !r) return std::unexpected(r.error());
    if (auto r = core::write_config_value(root, "agents", "client", std::string(client_id == "claude" ? "claude" : "any")); !r) {
      return std::unexpected(r.error());
    }
  }
  return out;
}

AiHealth check_ai_health(const core::Config& cfg, const DiscoverOptions& opts) {
  AiHealth h;
  if (cfg.mcp()) {
    if (cfg.mcp_launch == "custom") {
      if (core::trim(cfg.mcp_launch_template).empty()) {
        h.state = AiHealth::State::McpNoClient;
        h.summary = "MCP launch template empty";
        h.detail = "[agents] launch = \"custom\" needs [agents] launch_template";
        return h;
      }
      h.state = AiHealth::State::Ready;
      h.summary = "MCP (custom launcher)";
      return h;
    }
    if (!cfg.mcp_launch.empty()) {
      std::string def_bin = cfg.mcp_launch;
      std::string cmd = (cfg.mcp_launch_command.empty() || (cfg.mcp_launch != "claude" && cfg.mcp_launch_command == "claude"))
                            ? def_bin
                            : cfg.mcp_launch_command;
      auto bin = exe_find(opts, cmd);
      if (bin.empty()) {
        h.state = AiHealth::State::McpNoClient;
        h.summary = "MCP launcher not found";
        h.detail = fmt::format("[agents] launch = \"{}\" needs '{}' on PATH", cfg.mcp_launch, cmd);
        return h;
      }
      h.state = AiHealth::State::Ready;
      h.summary = fmt::format("MCP (launch: {})", cfg.mcp_launch);
      return h;
    }
    h.state = AiHealth::State::Ready;
    h.summary = cfg.mcp_claude_only() ? "MCP (Claude Code)" : "MCP";
    return h;
  }

  // API mode.
  if (cfg.models.empty()) {
    h.state = AiHealth::State::NoModels;
    h.summary = "AI not configured";
    h.detail = "No [models.*] tiers in karkas.toml. Connect an API or MCP client in Settings -> AI.";
    return h;
  }

  // Check active tiers (prefer those referenced by roles/levels, else all configured tiers).
  std::set<std::string> active_tiers;
  for (const auto& [_, t] : cfg.roles) {
    if (!t.empty() && t != "auto") active_tiers.insert(t);
  }
  for (const auto& [_, t] : cfg.levels) {
    if (!t.empty()) active_tiers.insert(t);
  }
  if (active_tiers.empty()) {
    for (const auto& [name, _] : cfg.models) active_tiers.insert(name);
  }

  std::unique_ptr<CurlTransport> owned_http;
  IHttpTransport* http = opts.http;
  int ready_count = 0;
  std::string first_missing_env;
  std::string first_unreachable_url;

  for (const auto& name : active_tiers) {
    const auto* t = cfg.tier(name);
    if (t == nullptr || t->model.empty()) continue;
    if (t->is_mcp()) {
      ++ready_count;
      continue;
    }
    if (t->provider == "openai_compat" && is_local_url(t->base_url)) {
      if (!opts.probe_local) {
        ++ready_count;
        continue;
      }
      if (http == nullptr) {
        owned_http = std::make_unique<CurlTransport>();
        http = owned_http.get();
      }
      auto m = fetch_models(t->base_url, t->api_key_env, *http, opts.probe_timeout_ms, opts.get_env);
      if (m) {
        ++ready_count;
      } else if (first_unreachable_url.empty()) {
        first_unreachable_url = t->base_url;
      }
    } else {
      std::string env_name = t->key_env();
      if (env_get(opts, env_name)) {
        ++ready_count;
      } else if (first_missing_env.empty()) {
        first_missing_env = env_name;
      }
    }
  }

  if (ready_count > 0) {
    h.state = AiHealth::State::Ready;
    h.summary = "API";
    return h;
  }
  if (!first_unreachable_url.empty()) {
    h.state = AiHealth::State::LocalUnreachable;
    h.summary = "Local AI offline";
    h.unreachable_url = first_unreachable_url;
    h.detail = fmt::format("Cannot reach local server at {}", first_unreachable_url);
    return h;
  }
  if (!first_missing_env.empty()) {
    h.state = AiHealth::State::MissingKey;
    h.summary = first_missing_env + " not set";
    h.missing_env = first_missing_env;
    h.detail = fmt::format("Set {} in the environment, or switch AI in Settings -> AI.", first_missing_env);
    return h;
  }
  h.state = AiHealth::State::NoModels;
  h.summary = "AI not configured";
  h.detail = "No usable model tier in karkas.toml.";
  return h;
}

std::string discovery_to_json(const DiscoveryResult& res, const fs::path& project_root, const core::Config* cfg,
                              const AiHealth* health) {
  json j;
  j["apis"] = json::array();
  for (const auto& a : res.apis) {
    j["apis"].push_back({{"id", a.preset_id},
                         {"name", a.name},
                         {"provider", a.provider},
                         {"base_url", a.base_url},
                         {"api_key_env", a.api_key_env},
                         {"local", a.local},
                         {"ready", a.ready},
                         {"installed", a.installed},
                         {"status", a.status},
                         {"models", a.models},
                         {"default_strong", a.default_strong},
                         {"default_medium", a.default_medium},
                         {"default_cheap", a.default_cheap}});
  }
  j["clients"] = json::array();
  for (const auto& c : res.clients) {
    j["clients"].push_back({{"id", c.id},
                            {"name", c.name},
                            {"found", c.found},
                            {"connected", c.connected},
                            {"binary", c.binary},
                            {"config_path", c.config_path.string()},
                            {"can_launch", c.can_launch},
                            {"launch_experimental", c.launch_experimental},
                            {"status", c.status}});
  }
  if (!project_root.empty() && cfg != nullptr && health != nullptr) {
    j["project"] = {{"root", project_root.string()},
                    {"mode", cfg->agents_mode},
                    {"health", health->summary},
                    {"detail", health->detail}};
  }
  return j.dump(2) + "\n";
}

}  // namespace kk::llm
