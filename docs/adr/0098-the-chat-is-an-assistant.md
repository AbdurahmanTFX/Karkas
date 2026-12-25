# 0098 — The chat is an assistant that has Karkas

Status: accepted, 2026-12-23 (amends ADR 0019, 0034, 0039, 0052)

## Context

A plain message of the chat of karkas-gui became `karkas task "<text>"` (ADR 0019): a ticket, the project built and tested as it is, the
orchestrator. "привет" made ticket T-0011 of this repository and a build of the whole project. A question got a ticket too, and nothing
could be talked over before it was done. The user asked: the chat is to be an ordinary chat with the AI chosen in the AI settings; that AI has a
layer that uses Karkas and all functions of the present chat, so that the AI itself sees what is talk and what is a request, and a
discussion passes naturally into the implementation, in the same window.

## Decision

1. **`karkas talk "<message>"`**: one run of a new role, `assistant` (`templates/prompts/assistant.txt`), through the same agent loop as every other
   agent. An API key, a local server and an MCP client (started headless, ADR 0076) serve it alike. The chat sends every message that is no `/command`
   there. Nothing is decided by words of the message in the program: the AI answers, or calls a tool first.
2. **An answer in plain words ends the run** (`AgentSpec::converses`, outcome `answer`). Other agents still end by a tool. Words that stand next to calls are
   shown at once. A turn for an MCP client says how the human is answered: `kk_agent_act(turn, calls=[], text="...")`. A client that serves the queue by
   hand gets the runs of the agents the assistant started in between, and is sent back to the assistant's run when they have ended.
3. **The conversation** is the record the window kept already, `.karkas/chat.jsonl` (`project/conversation.hpp`); the engine reads it, the window and
   `karkas talk` in a terminal write it. What was said goes to the model as turns of the human and of the assistant; what the program did (a command and
   its result, a ticket) as short notes on the human's side, so that the model does not learn to write such notes itself. Only the end of a long
   conversation goes along: it is cut into chapters (24 KB, for an MCP client 8 KB), the last whole one and the current one are sent, so the
   beginning of a request stays the same from message to message and the caches of the APIs work.
4. **Its tools are the functions of the chat.** The steps of the agents, in the same process: `kk_task`, `kk_debug`, `kk_ticket_run`, `kk_design`, `kk_expand`,
   `kk_implement`, `kk_approve`, `kk_reject`. They return when the work is done, and the assistant tells the result. Every other command of the chat:
   `kk_command(args)`, a child process. To look things up: the views of the MCP server (`kk_view`, `kk_locate`, `kk_code`, ...) and `read_file`,
   `list_dir`, `grep` over the whole project. It writes no file of the project itself. Work stays inside the blocks the human selected.
5. **An approval needs the human's words.** `kk_approve` takes a quote; the program looks for it in what the human wrote in this conversation and refuses
   without it (not with `[agents] auto_approve`), also when the message it stands in names another change. `kk_command` runs a list of commands and asks
   for such a quote where one settles something, sends it out of this computer, changes much or asks a model about many parts at once (`ticket run-ready`,
   `spec mark`). Approve and Reject under an answer stay; Approve
   is a message too: the program approves, then the assistant reads that and goes on with what it was for (`karkas talk --approve C-0001 "..."`).
6. **Which AI**: `[roles] assistant`, else a model pinned for the project (level 0), else the level the orchestrator has. Where that is `strong` (or chosen by the
   difficulty) it is `medium`, when there is one: a talk needs an AI that answers soon. First row of "Who works where".
7. **The window**: one input without modes. The answer is drawn as Markdown that can be selected, with which AI it was, what it cost and how long it
   took under it, the tickets it worked on, the changes that wait and the next steps as buttons: the program says these three itself, whatever the words
   of the answer are. It is shown when it is written, also while the client's session still ends. A message written meanwhile waits its turn and
   can be taken back. A link opens a file of the project in the window or a web address in the browser, nothing else. `/task`, `/debug` and the
   other commands go around the assistant as before. A project without blocks: the idea is talked over, `kk_design` starts the architect.
   A notes project: `karkas talk` runs the notes assistant (ADR 0039), which knows the conversation now and may answer in plain words too.

## Rejected

- Words in the program that decide what is talk ("привет", a question mark): wrong in the next language and the next sentence.
- Every client driven by its own chat protocol (`claude --resume`, ...): each needs its own code, its own permissions, and an API key none of it.
- The assistant writes the code itself: a second worker beside the workers, without their sandbox, tests and guarantees.

## Consequences

- A message costs one request of a few thousand tokens; "привет" starts no ticket, no build, no test.
- With an MCP client every message starts a session of it, so an answer takes longer than from an API or a local server. It comes as a whole, not word by word.
- The session of the assistant waits while its agents work. When the program is killed meanwhile (the window closed), the session is told that its run has
  ended; before, it would have asked for the next turn for ever.
- While agents work for the chat the assistant waits for them, so what is written then is answered after the work.
- What the assistant starts is as slow and as paid as before; the prompt lets it start work only for what the human asked.
- Tests: scripted models; the program itself against an HTTP server of the test.
