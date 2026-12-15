# 0075 — The MCP client starts by itself, and one yes is enough where it does not

Status: accepted, 2026-12-16 (changes the default of 0029 and 0055)

## Context

In mode mcp an agent's turn waits for an MCP client. `[agents] launch` starts a headless Claude Code for it, but its
default was "no". The user chose "MCP client: Claude Code" in the settings, gave a task and the agent waited: nothing
said that nobody would come (T-0003). The bar over the chat said "Tell it: serve the karkas agents". The user typed
that into the chat of Karkas, and it could not be sent: the chat runs one command at a time, and the command that
runs is the very one that waits. Enter did nothing, the Send button was Stop.

## Decision

**By itself.** A project without the line has `launch = "auto"` (`load_config`; the user asked for it):
`llm::resolve_launch` answers Claude Code when it is installed. It answers "none" when
- the engine was started by an MCP client's `kk_task` (`karkas mcp` sets `KARKAS_SERVED_BY_CLIENT`): that client serves
  the turns, as its instructions say;
- another client is connected to the project and Claude Code is not, and `[agents] client` is not "claude": the user
  works with that one.

"No" in the settings is written as `launch = "off"`. A line already in a file means what it meant, the empty one
included. The health of the AI, the CLI's notice and the settings use the same answer.

**One yes.** Where no client starts by itself, the engine still has its launcher, which waits for the user's yes
(`McpQueue::allow_client`, the file `.karkas/mcp/client_allowed` with the time). The yes counts for the engines running
at that moment; the next command waits again. It is given
- by the button "Claude Code" in the bar over the chat;
- by the words `serve the karkas agents` in the chat, also while a command runs: they are never a task.

Turns meant for another client (ADR 0056) are not Claude Code's: the chat names the client to tell.

## Consequences

- A task in mode mcp uses the user's Claude subscription without a question, as `launch = "claude"` did before.
- A config made in code (`core::Config{}`) still starts nobody: tests never start a real client.
- The sessions belong to the engine of the task: they end with it, as before.
