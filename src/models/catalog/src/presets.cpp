#include "kk/models/presets.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/text.hpp"
#include "kk/project/config.hpp"

namespace kk::models {

namespace {

// "Gemini Neon (High)", "gemini-4-neon-high" -> "gemini-neon"; "Claude Opus 5.5 (High)" -> "claude-opus-5-5".
std::string plain_model(std::string_view model) {
  std::string m = base::to_lower(base::trim(model));
  if (const auto at = m.rfind(" ("); at != std::string::npos && m.ends_with(')')) m.resize(at);
  std::ranges::replace_if(m, [](char c) { return c == ' ' || c == '.'; }, '-');
  for (std::string_view effort : {"-none", "-minimal", "-low", "-medium", "-high", "-xhigh", "-max"}) {
    if (m.ends_with(effort)) {
      m.resize(m.size() - effort.size());
      break;
    }
  }
  if (constexpr std::string_view kFour = "gemini-4-"; m.starts_with(kFour)) m = "gemini-" + m.substr(kFour.size());
  return m;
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
          // The prices of kGemini below. 2.5 Pro and Flash are given up by Google (aistudio.google.com/docs/models, 2026-12-26).
          {"gemini-4-carbon", 4.0, 20.0, 0.20},
          {"gemini-4-neon", 3.0, 15.0, 0.15},
          {"gemini-helium", 1.5, 7.5, 0.075},
          {"gemini-4-carbon", "gemini-4-neon", "gemini-helium", "gemini-4-hydrogen"},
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

std::optional<project::Price> list_price(std::string_view model) {
  const auto name = plain_model(model);
  if (name.empty()) return std::nullopt;
  auto price = [](double in, double out, double read) {
    project::Price p;
    p.input = in;
    p.output = out;
    p.cache_read = read;
    return p;
  };
  // The models Antigravity runs: ai.google.dev/gemini-api/docs/pricing, the standard tier, read on 2026-12-19. (From
  // 2027-01-12 Google also bills cache writes of Gemini 4, at 1.25x the input price: Antigravity does not report them.)
  static const std::map<std::string, project::Price> kGemini = {
      {"gemini-carbon", price(4.0, 20.0, 0.20)},
      {"gemini-neon", price(3.0, 15.0, 0.15)},
      {"gemini-helium", price(1.5, 7.5, 0.075)},
      {"gemini-hydrogen", price(1.5, 7.5, 0.075)},
  };
  if (auto it = kGemini.find(name); it != kGemini.end()) return it->second;
  for (const auto& preset : provider_presets()) {
    for (const auto* t : {&preset.strong, &preset.medium, &preset.cheap}) {
      if (t->input_price > 0 && plain_model(t->model) == name) return price(t->input_price, t->output_price, t->cache_read);
    }
  }
  return std::nullopt;
}

}  // namespace kk::models
