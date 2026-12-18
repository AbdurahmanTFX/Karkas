# 0088 — A chat that stays small

Status: accepted

## Context

ADR 0087 lets a chat be cleared. This one is about what a chat reads while it works, and about knowing when to clear it. Measured with
`karkas chat` on 2026-12-19, the chats of Claude Code on this project and on Test_game: 46 to 1264 steps, 175K to 570K tokens a step, while a new
chat starts with 28K to 43K. Nearly all of it is the chat itself read again. On the side of the agents, 27 of the 77 sessions of the first web
site ($0.67 of $3.69) were the orchestrator's `ask` about blocks of a few kilobytes.

## Decision

1. **A meter.** `metrics::chat_usage` reads the transcript of Claude Code (each call once, without subagents): steps, size, cache, output;
   `karkas chat` lists the project's chats with their price, and `kk_now(done=...)` ends with the line of the chat that calls.
2. **When to start anew.** A Stop hook (`karkas chat --stop-hook`) tells the user, not the model, when the chat passed `[limits] chat_tokens` (100K),
   and again at each half of it more. At most once per message of the user, and it costs no tokens. With the price factors of karkas.toml
   (cache read 0.1, written for an hour 2.0) a new chat of 40K pays back after about 4 steps at 230K, 13 at 100K and 80 at 50K: 100K is the border,
   the end of the task stays the moment.
3. **Code in pieces.** `core::pieces_of` finds the definition of a name in the text (braces, or indentation, or `end`), without a compiler and
   without the index; `Index::code_of` (`kk_code`, `karkas code`) searches a block with it. Agents have it as `name` of `read_file`. A PreToolUse
   hook on Read (`karkas chat --read-hook`) refuses a whole code file of a block over `[limits] read_bytes` (24000) and names the call to make. A Read
   with offset or limit passes, and so does everything that is no code of a block.
4. **Short answers.** `kk_drift` without a block counts the warnings with examples once there are more than 15; `kk_changes` lists what waits and the
   last five; `kk_run_tests` answers with one line when nothing fails.
5. **An `ask` about a small block is answered with its code** (`[limits] ask_code_bytes`, 12 KB without tests), by the program. The plan was to
   give the orchestrator all code of a small project at once; that puts about 12K tokens into every orchestrator run, also into those that ask nothing. The
   invariant of libs.agents says now when the orchestrator sees code (C-0005). It also gets `decided` and `tried` of `karkas now`.
6. **Repairs without a model.** `agents::fix_simple`: a page that names a missing file, when exactly one file of the project has that name; a header of
   the standard library that GCC or Clang misses, by a table of names. Only impl/ and tests/, never api/ or generated files. A ticket runs it
   before the repair agent and checks the project again; `karkas fix` does it alone.
7. **The model of the chat** is a setting of the project: `karkas ai connect claude --chat-model sonnet` writes `model` into `.claude/settings.json`.
   Not by default: it is the user's choice.
8. **D09 looks at what stands before the name**: `std::chrono::system_clock::now()` is no call of `now()` of a block (T-0007).

## Consequences

- The hooks run the program on each Read and at the end of each answer. They say nothing when they cannot read their input, and never fail a tool.
- The format of the transcripts belongs to Claude Code and may change; then the meter shows nothing and the rest works.
- `pieces_of` reads text, not a syntax tree: a definition made by a macro is not found. `kk_code` says so, and Read with offset and limit stays.
- Other clients have no hooks: they get `kk_code`, the short answers and the line of the guide.
