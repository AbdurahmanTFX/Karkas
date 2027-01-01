# The agents of Karkas

[Русская версия](agents.ru.md) · [What Karkas can do](features.md)

> **Switched off for now** ([ADR 0128](adr/0128-the-agents-of-karkas-are-switched-off.md)). Your own AI does the work, in its own chat, and Karkas is its tool. The agents stay
> in the code and are tested, but no setting and no command starts them. What stands here is how they work when they are on.

Besides the way where your AI does everything, Karkas has agents of its own: a strong model sees only the schema, cheap ones work inside one block each, and
they talk in short tickets. `karkas mode api` has them answered by models with a key or on a local server, `karkas mode mcp` by your MCP client.

## What they do

- **Any AI**: a key (Anthropic, OpenAI, Gemini, DeepSeek, OpenRouter), a local server (Ollama, LM Studio, llama.cpp) or a
  client on your subscription (Claude Code, Cursor, Codex CLI, Gemini CLI, Antigravity, VS Code). Each level and each block may
  have its own. When a cheap model fails, a stronger one takes over. The cost is counted by role and by ticket.
- **The chat is your AI, and it has Karkas**: ask how the project works, talk an idea over, then say "do it". It gives
  the agents the work and tells what came of it. A greeting or a question starts nothing
  ([ADR 0098](adr/0098-the-chat-is-an-assistant.md)).
- **A ticket finishes by itself**: the project is built before the first agent, so nobody answers for what was broken before,
  and the work closes only after the whole project builds and its tests pass ([ADR 0085](adr/0085-tickets-finish-by-themselves.md)).
- **A repair is tried by somebody else**: the ticket of a bug closes only after another agent has tried to break the repair
  and could not ([ADR 0100](adr/0100-checks-run-to-their-end-and-a-repair-is-tried-by-another.md)).
- **The designer** looks at screenshots of the finished page or program and sends back what is wrong with the picture. The
  chat switches the designer and the tester off for work that does not need them
  ([ADR 0093](adr/0093-the-designer-and-agents-switched-off.md)).
- **MCP server** (`karkas mcp`): your own AI client gets the schema, the checks and the proposals of changes as tools, and can take
  the turns of Karkas's agents.
- Outside C/C++, a project of up to 12 blocks and 200 KB of code is the work of one session: one agent writes all of it
  ([ADR 0092](adr/0092-a-small-project-is-one-session.md)).

```sh
karkas talk "how does a frame get to the mixer?"    # the chat of the window in a terminal
karkas task "add a reverb effect"                   # work for the agents
karkas debug "the sound crackles"                   # a bug: they find the block by the schema
karkas cost --by role
```

```toml
[models.local]                     # one more, beside strong, medium and cheap
provider    = "openai_compat"
model       = "qwen3-coder"
base_url    = "http://localhost:11434/v1"
api_key_env = "OLLAMA_API_KEY"     # the name of the variable, never the key

[levels]
0 = "strong"                       # the project: orchestrator and architect
```

## Chat

The chat is a talk with the AI you connected, and this AI can use Karkas. Write as to a colleague; it sees by itself
whether you talk or want something done.

| You write | What happens |
|---|---|
| "hello", "how is the sound mixed?" | an answer; it looks into the schema and the code when it has to. Nothing is changed, built or tested |
| "what if every user had a profile?" | you talk it over: it knows the project and what was said before, and starts nothing yet |
| "good, do it", "add a reverb", "the volume is not saved" | it gives the agents a ticket with all you agreed on, waits for them and tells what came of it |

What it does before its answer stands in one line over it, a click opens the steps. Under the answer stand the tickets
it made and the changes that wait for you, with Approve and Reject. It approves nothing without your words: say it in
the chat or press the button, then it goes on with what the change was for. With "Approve changes by itself" in the menu
of the chat nothing waits. A link in an answer opens the file in a tab, a web address in the browser.

While an answer is being written or agents work, you can write on: the message waits its turn, the cross under it
takes it back. A sketch you approve meanwhile waits in the same way: until its turn comes it is a draft, and what you
still draw goes along. If you close the window before that, the next window shows the message as "Not sent": the arrow
under it sends it, the cross puts it back into the box. The square stops what runs. "Clear the conversation" begins a
new one: the AI knows what stands in the chat, of a long one its last part.

You can select and copy text of an answer, tables too: between the cells of a row stands a tab, so a table goes into a
spreadsheet as it is.

Every message is one request to the AI, a greeting too. Which model answers: Project → Who works where, the first row of
"By role" (`[roles] assistant`). By default it is the model chosen for the whole project, otherwise the medium one. An MCP
client is started anew for every message, so it takes longer to answer than a model by key or on your own server.

Under the text stands what the message is about: the whole project, a block, the selected blocks or a ticket. Agents
may change only that. When something outside has to change, they leave it and say what and where.

A text that begins with `/` goes past the assistant: the command starts at once. The list opens with the first `/`.

| For | What happens |
|---|---|
| `/worker <text>` | the worker writes code |
| `/tester <text>` | the tester writes or corrects tests, never the code |
| `/architect <text>` | the architect changes cards and api, writes no code |

The orchestrator gets such a request first and picks the block; there the named agent takes it.

| Command | What it does |
|---|---|
| `/task <text>`, `/debug <text>` | a ticket for a piece of work, or for a bug, without a talk |
| `/design <idea>` | the architect makes the first level |
| `/expand <block>` | develops a block into smaller ones |
| `/ticket run <id>` | gives a ticket to the agents |
| `/approve <id>`, `/change reject <id>` | decides a change |
| `/ask <block> <question>` | a question to the agent of a block, changes nothing |
| `/check`, `/test` | compares the schema with the code, runs the tests |

Enter sends, Shift+Enter starts a new line.

When the work of a ticket is done, the designer looks at the program in screenshots (a page in a headless browser, any
other program by `[design] screenshot_command`) and sends back what is wrong with the picture, at most twice. The
screenshots stay in `.karkas/design/`. The menu by the input → Agents switches the tester and the designer off and on
(`[agents] tester`, `designer` in karkas.toml). One switched off shows as a chip by the input; a click switches it on.
Without the tester no new tests are written, the existing ones still run, and nobody but its author tries the repair of a
bug.

Before the ticket of a bug closes, another agent (the tester) tries to break the repair. What it breaks goes back to the
block in the same ticket, at most three times; after that the ticket is yours, as "fixed in part". Builds and tests run as
long as they need: only what has printed nothing for ten minutes is ended (`[limits] silence_s`), and Stop ends them too.
A run that was ended counts as "not finished": the ticket stays open.

## Tickets and agents

A ticket is one piece of work: facts, status, what was done. Agents read it as it is written at their next run, so you
may correct it by hand. A ticket an agent works on cannot be saved: stop the agent first.

Tickets that share no block can run at the same time. Stop ends an agent after its current step and leaves
the ticket open.

A ticket that stopped on something only you resolve is not run again while nothing changed: its cards, api/,
approvals and the AI the agents run on. When you connected another AI since, the ticket says so and has "Continue
with the new AI". When nothing changed and you want another try anyway, the refusal in the chat has "Run anyway".

Clearing a list changes only the view. Tickets, journals and test results stay on disk, Restore shows them again.

## Their AI

Project → AI connections. One AI is enough for them; several can share the work.

- **API**: Anthropic or anything compatible with OpenAI. Karkas keeps the *name* of the environment variable with
  the key, never the key. `export DEEPSEEK_API_KEY=...` before starting Karkas.
- **Local server**: Ollama or LM Studio, found when it runs.
- **MCP client**: Antigravity, Claude Code, Cursor, Codex and others on your subscription. Connect registers Karkas in
  the client; the client then takes the turns of the agents. Headless clients connected to the project start by
  themselves when the switch in Project → MCP is on; when it is off, let the client answer the waiting agents once via
  the button over the chat or the message `serve the karkas agents`, also while the task runs. A connected AI of
  "On this computer" has Disconnect in place of its state: a client loses Karkas and its AI leaves the project; a key
  or a local server takes its AIs (`[models.*]` of that provider) out of the project. The roles, levels and blocks
  that used them go back to their defaults.

Project → Who works where: a block beats its level, a level beats the role. The rest takes the default of its role.

**Model**: every list shows the models you can use, each once, by its name: Haiku 5.5, Sonnet 5.5, Opus 5.5. With several connections (a key, Claude Code,
Antigravity) each has its own group. The quiet words at the right say what the project has a model for; "auto, by size of the task" picks between those three by itself.

**Thinks**: how long the model thinks before it answers. More of it makes a hard task come out better, but takes longer and costs more. "as usual" leaves it to the
model. For the task at hand both stand in the menu of the chat; a chip beside the message says so until you click it away. A client that has no such setting is not
offered one.
