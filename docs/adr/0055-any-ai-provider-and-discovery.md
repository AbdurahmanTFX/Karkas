# 0055 — Provider-neutral AI, automatic discovery, and one-click API / MCP setup

Status: accepted (extends ADR 0011, ADR 0013, ADR 0024, ADR 0029)

## Context

Karkas originally shipped with Claude-centric defaults: `karkas init` wrote Anthropic `[models.*]` tiers,
`CLAUDE.md` and `.claude/agents/`; mode `mcp` restricted tier selection to Anthropic models and assumed
Claude Code subagents; `RunLauncher` only knew `claude -p`; and the GUI had no way to discover what AI
providers or MCP clients were actually installed on the user's computer.

Users without Claude (using DeepSeek, OpenAI, Gemini, OpenRouter, local Ollama / LM Studio / llama.cpp, or
MCP clients such as Antigravity, Cursor, VS Code, Codex CLI, Gemini CLI, Windsurf, OpenCode, Qwen Code) saw
only Claude defaults and had to edit `karkas.toml` and MCP client configs by hand.

## Decision

- **HTTP GET and AI discovery (`libs/llm`: `http.{hpp,cpp}`, `discover.{hpp,cpp}`):**
  - `IHttpTransport` gains a `get()` method (with a default unsupported implementation so existing replay/mock
    transports need no changes) and `HttpRequest::timeout_ms` for fast localhost probing (~350 ms).
  - `llm::provider_presets()` catalogs cloud and local providers (DeepSeek, OpenAI, Anthropic, Google Gemini,
    OpenRouter, Groq, Mistral, xAI, Ollama, LM Studio, llama.cpp, vLLM, Jan) with default endpoints,
    environment variable names, suggested models, and known cloud list prices.
  - `llm::discover()` scans environment variables (checking only presence, never reading or storing keys;
    ADR 0011 holds), probes running local servers (`/api/tags`, `/v1/models`) while also detecting installed
    local binaries/directories when stopped, and detects installed MCP clients on `PATH` and in known config
    locations (`claude`, `agy`, `codex`, `gemini`, `cursor`, `windsurf`, `vscode`, `opencode`, `qwen`, `goose`,
    plus `generic` `.mcp.json`). All OS/HTTP hooks are injectable so unit tests run deterministically with no
    network.
  - `llm::apply_api_preset()` writes `[models.strong/medium/cheap]`, known `[prices]`, resets stale
    `base_url`/`api_key_env` keys, and sets `[agents] mode = "api"`.
  - `llm::connect_mcp_client()` merges a `karkas` MCP server entry into the chosen client's config file
    without clobbering existing entries (`.mcp.json`, `~/.gemini/config/mcp_config.json`, `.cursor/mcp.json`,
    `.vscode/mcp.json`, `.codex/config.toml`, `opencode.json`, etc.) and switches `karkas.toml` to
    `[agents] mode = "mcp"` with `[agents] client = "any"` (or `"claude"` for Claude Code).
  - `llm::check_ai_health()` evaluates whether the active project configuration is ready (`Ready`, `NoModels`,
    `MissingKey`, `LocalUnreachable`, `McpNoClient`).

- **CLI (`karkas ai`, `karkas init`, `karkas mode`):**
  - `karkas ai [--all] [--json] [--no-probe]` shows detected APIs and MCP clients; `karkas ai use <provider>`
    applies a preset (with live local model selection or `--model`/`--strong`/`--medium`/`--cheap`);
    `karkas ai connect <client>` registers `karkas mcp` and enables MCP mode.
  - `karkas init` writes provider-neutral templates (`templates/target/karkas.toml`, `karkas_notes.toml` with
    commented examples) and always writes `AGENTS.md` (cross-client standard). `CLAUDE.md` and
    `.claude/agents/` are written only when Claude Code is detected, explicitly requested, or already present.
    `karkas init` auto-populates `[models.*]` from the best detected API (or honours `--ai <id|mcp:client|none>`).
  - `karkas mode [api|mcp] [--client any|claude] [--fit]` exposes the MCP client policy.

- **MCP mode open to any client & generalized launcher:**
  - `[agents] client = "any" | "claude"` (default `"any"`). Under `"any"`, MCP turns are served by any
    connected client without requiring Claude tiers or even `[models.*]` entries in `karkas.toml`; tier names
    act as hints and `metrics::is_local_provider` treats unpriced `mcp` runs as `$0.00` while preserving
    ADR 0031 pricing when models are listed in `[prices]`.
  - `[agents] launch` accepts `"claude"`, experimental `"codex"` / `"gemini"`, and `"custom"` with
    `[agents] launch_template` supporting `{prompt}`, `{model}`, `{tier}`, `{run}`, `{mcp_config}`, `{project}`
    (tokenized without shell interpretation).

- **GUI (`apps/gui`):**
  - New **Settings -> AI** page (and **Karkas -> Connect AI...**) runs discovery on a background thread
    (preserving the invariant that the UI thread never blocks on network), displays detected APIs and MCP
    clients with one-click **Connect API** / **Connect MCP** buttons, and offers a copyable `.mcp.json` snippet.
  - A **First-Run AI Setup Wizard** opens automatically when a project has no usable AI configuration.
  - The API form adds a **Preset** selector, live **Fetch models** querying on a background thread, model
    dropdowns for all providers, and recognizes localhost URLs as needing no API key.
  - The status bar displays AI health warnings (`AI: not configured`, missing key, local offline) and links
    directly to AI setup. All new strings have Russian translations (`i18n_ai.inc`).

## Consequences

- Existing projects configured for Anthropic / Claude Code keep working unchanged (`claude` subagents,
  `launch = "claude"`, ADR 0031 cost accounting, `karkas bench`).
- Users without Claude can run `karkas init` or open `karkas-gui` and connect DeepSeek, OpenAI, Gemini,
  OpenRouter, Ollama, LM Studio, Antigravity, Cursor, VS Code, Codex, or any MCP client in one step.
- The `codex` and `gemini` headless auto-launch presets are marked experimental until verified against live
  installations of those CLIs; `launch = "custom"` lets any CLI be wired via `launch_template`.
