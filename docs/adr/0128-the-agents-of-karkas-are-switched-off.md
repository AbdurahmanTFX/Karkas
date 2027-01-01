# 0128: The agents of Karkas are switched off for now

Date: 2027-01-01. Status: accepted. Suspends the modes "api" and "mcp" of ADR 0024 and 0123.

## Why

The user: "switch it off completely in the program for now: it stays in the code, but it is not used in any way", of the agents on the chosen AIs; a day
later of both: "leave only the new mode, and take the setting 'Who does the work' out, there is one mode anyway". Who works with Karkas has an AI in a chat
of its own (mode "tool", ADR 0123). Agents that call a model with a key, or that have a client answer their turns, are a second way to the same thing.

## Decision

One switch, `project::own_agents_on()` in `project.config`. It answers no. Where it does:

1. **No setting brings them.** `load_config` reads a project with `mode = "api"`, with `mode = "mcp"` or without a mode as "tool". The file is not written
   anew: with the switch on the project is what it was. `karkas mode` says why it is not what the file says.
2. **No model is called.** `models::make_provider` is the one door to a model with a key, on a local server or of Karkas AI. It refuses. Nothing goes
   around it, not `karkas llm`, `karkas shop ask`, `karkas spec mark`, and not a `[models.*]` that a file holds.
3. **None is looked for.** `models::discover` names the AI clients only, reads no key from the environment and asks no server of this computer.
4. **None is connected or offered.** `karkas mode api`, `karkas mode mcp`, `karkas ai use` and `karkas init --ai <provider>` refuse before they write
   anything; the commands that start agents say what to do instead. The MCP server offers no tool of the agents.
5. **Nobody is asked.** The page with "Who does the work" is not in the settings, and the window offers nothing that nobody would answer: "Find with AI"
   of the library gives the description to the user's AI, "Write the promises" is not shown, a notes project has the panel "Task" instead of its chat.

The code stays and its tests run. They switch the agents on by the variable `KK_TEST_OWN_AGENTS`, which only a program that was built with tests reads
(`KARKAS_TESTS`); the packages are built without.

To bring them back: `own_agents_on()` gives true. The texts of the program ask the switch too; the documents and the settings of a new project speak of
the agents as switched off, and `templates/target/karkas_guide_agents.md` is added to the guide where a server has agents.

## Consequences

- A project of the old modes opens as one of the user's AI. Its chat and the tabs "Agents" and "Costs" are not shown; what they held stays on the disk.
- Who had no AI with a chat of its own, only a key, has nobody who works. The window and the program say how to connect one.
- A model of one's own for the formulas (docs/own-model.md) cannot be used meanwhile.
- What a block had as its AI in the old modes, a model behind a key, does not count. An AI with a chat can be chosen for it (ADR 0131).
