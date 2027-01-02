# 0130: An AI of the user is opened from the window

Date: 2027-01-01. Status: accepted. Adds to ADR 0123.

## Why

The user, of the panel "Task": "there should be a button here that starts the AI on the computer, when one clicks on Claude Code or OpenCode. Shorten the
small grey explanations, they are too wordy." The panel named the AIs and told the person to go to their chat.

## Decision

1. **A row with a connected AI is a button.** It opens the AI's own chat in the folder of the project: Claude Code, Antigravity, Codex, Gemini, Qwen, OpenCode and
   Goose in a terminal, Cursor, Windsurf and VS Code in their window. The chat stays separate, as decided in ADR 0123: nothing is read from it and nothing ends it.
2. **The terminal** is `$TERMINAL`, else the first known one (`kk/base/terminal.hpp`; the editor of ADR 0073 uses the same). On Windows it is a console. A shell stays
   open after the AI, so that an error can be read. Without a terminal the command to type is said.
3. The program does not see that Karkas itself was started by an AI: Claude Code would take the chat for a part of the other one.
4. **The grey lines** of the panel are short or gone. What a control does is said under the mouse.

## Consequences

- What a person chose in the client (its rights, its model) holds: Karkas passes a model only for a block that has one (ADR 0131).
- An AI whose program is not on this computer, only its settings, is named and cannot be opened.
