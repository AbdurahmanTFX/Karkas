# 0076 — Automatic launch is an on/off switch and starts the AIs connected to the project

Status: accepted, 2026-12-16 (extends 0075)

## Context

In Settings → MCP, "Start the client by itself" offered a six-choice dropdown (`auto`, `off`, `claude`, `codex`,
`gemini`, `custom`), where `auto` only knew Claude Code. A user who connected Antigravity (`agy`) to the project had no
Antigravity option in the dropdown, picked `Gemini (experimental)` and got `[agents] launch = "gemini" needs 'gemini'
on PATH`. When automatic launch was turned off, `serve the karkas agents` in the chat also checked only for Claude Code
and refused turns meant for Antigravity, leaving the command unsent in the input box while the task waited.

## Decision

- **On/off switch in Settings → MCP.** "Start the client by itself" is a toggle switch (`"auto"` when on, `"off"` when
  off). Specific client names and `custom` in `karkas.toml` remain valid for CLI configuration.
- **The project's own clients start.** In `launch = "auto"`, `llm::launch_clients` finds the MCP clients connected to
  the project that have a headless CLI installed on the machine (`agy -p`, `codex exec`, `gemini -p`, `qwen -p`,
  `opencode run`, and `claude -p`), preferring tiers configured in `[models.*]` of the project and falling back to
  Claude Code when installed and no other client is connected. `RunLauncher` routes each waiting turn to its bound
  client (or the project's first ready client when unbound).
- **One yes for any headless client.** When the switch is off, the Play button in the waiting bar over the chat and the
  serve request in the chat (`serve the karkas agents`, `serve karkas agents`, `kk_agent_next`, `/serve`) work while a
  command runs, clear the input field, and allow `RunLauncher` to start the project's ready headless client(s) for the
  waiting turns.

- **Outside the project, with a server only for the turns.** Every session starts in the launcher's folder outside
  the project (as Claude Code's did since ADR 0029): it finds no AGENTS.md or CLAUDE.md telling it to give tasks to
  kk_task, and `--full-auto` / `--yolo` have no files of the project to edit. Gemini CLI and Qwen Code find there a
  `.gemini/` / `.qwen/settings.json`, OpenCode an `opencode.json`, Codex gets `-c mcp_servers.karkas...` and
  `--skip-git-repo-check`: each names a karkas server with `--only-agent --client <id>`, in place of the one in the
  user's or the project's own config. Antigravity reads only the user's `~/.gemini/config/mcp_config.json`: its
  session has every tool of karkas and auto-approves them (`--dangerously-skip-permissions`, print mode cannot ask).
  Every client but Claude Code (whose flags allow only two tools) is told in its prompt to use only kk_agent_next and
  kk_agent_act.
- **An API tier's model goes only to its vendor's client.** In mode mcp the turns of an API tier go to a client too:
  its model is passed only to the client of that API's vendor (Anthropic → Claude Code, OpenAI → Codex, Google's API →
  Gemini CLI, DashScope → Qwen Code), in every launch mode; another client runs its own model
  (`agy --model deepseek-chat` would not start). A custom command takes `{model}` as it is.
- **A failed session says why.** A session that exits with an error is a warning with the last line of its stderr
  ("Error: Model seaglass-alpha-free has been deprecated."): in the terminal of the command and in the chat of
  karkas-gui. After the second try of a run it says that no session starts for it again.
- **The switch keeps what it does not show.** Off writes `launch = "off"`; on removes the line, and writes "auto"
  where the user's own config says "off" for every project. `launch_template` stays.
- **A session's PWD is its folder.** The environment of a session names the folder it starts in (PWD), not the one of
  the program that starts it: `opencode run` changes to `$PWD` before it reads its config, and with the PWD of
  karkas-gui (a folder inside another project) it served the karkas of that project; its `kk_agent_next` for the run
  answered "no turn waits yet" for ever and the run view said "Thinking..." (Test_game, 2026-12-17).
- **A run this project does not have is said at once.** `kk_agent_next(run=...)` for a run without a journal and
  without a turn answers that the name is wrong or the server is another project's, in place of waiting.
- **The run view tells waiting from thinking.** While no client has taken the turn of a run, its view says whom it
  waits for and how long ("Waits for OpenCode (1 min 07 s)"), not "Thinking...".
- **A connected client can be disconnected.** Settings → Connections: the menu of a connected MCP client has
  "Disconnect"; `karkas ai disconnect <client>` does the same (`llm::disconnect_mcp_client`). The karkas server leaves
  the file Karkas wrote for the client (a global file keeps an entry that serves another project; a file left empty
  goes), `[models.mcp_<client>]` leaves karkas.toml with the roles, levels and blocks of both modes that named it, and
  `[agents] launch` / `client` that named the client go back to their defaults. What the client registered itself
  (`claude mcp add`, `codex mcp add`, ...) is not edited: the answer names the command that removes it.
- **So can an AI of a key or a local server.** In "On this computer" a connected AI shows Disconnect in place of
  "Connected" (one click, for a client and an API alike). For an API (`llm::disconnect_api`, `karkas ai disconnect
  <provider>`; `--api` where a client has the same id, gemini) every `[models.*]` of the provider at its server goes
  (`karkas ai use` wrote strong, medium and cheap; "as one more" a tier of its own name) with the roles, levels and
  blocks that named them. Only pins written in karkas.toml are counted as taken back: a default that names a removed
  tier (architect → strong) stays, and the AI check of the project says that no AI is set.
- **Tests start no client of the machine.** The engine (`EngineOptions::discover`) and the chat (`Chat::set_discover`)
  look for clients where a test says: a client connected for every project on the developer's machine never starts
  in a test.

## Consequences

- Connecting Antigravity (or Codex, Gemini CLI, Qwen Code, OpenCode, Claude Code) to a project is enough for automatic
  headless execution when the toggle is on, and for one-click / one-command approval in the chat when the toggle is off.
- IDE-only clients without a headless CLI (Cursor, VS Code, Windsurf) continue to receive turns in their open editor.
- Antigravity keeps one karkas server for all projects: connecting it to another project leaves the turns of this
  project's `mcp_agy` tier waiting (`karkas ai` shows `karkas ai connect agy`).
- Verified with stand-ins of the clients only (argv, folder, config); with the real clients: Antigravity accepted the
  flags and reached kk_agent_next (Test_game, 2026-12-16), OpenCode failed on its own default model. OpenCode
  `run` with the session's PWD was checked to start the karkas server of the session's folder (2 tools), with
  karkas-gui's PWD the one of the other project.
