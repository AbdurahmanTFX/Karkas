# 0111 — Several projects are open as tabs, a block or a ready block opens as one of them

Status: accepted, 2026-12-26 (C-0097)

## Context

One window showed one project; to look into another one, the first had to be closed with its chat and its running agents. The user asked for tabs over the schema, for a block that opens as a project of its own, and for a block of the library as such a
project, only to look at.

## Decision

1. **A tab is a whole project**: its own reader, agents, chat, programs and place on the schema. The one in front is drawn; the others go on working. A dot marks a tab where work goes on; closing it asks first, as the work would stop.
2. **The strip stands under the menu, over everything of the project**; the menu stays the uppermost line of the window. Its first entry bears the name of the program ("Karkas", before: "File"): what stands there is about the program and its projects. With one project there is no strip. "Another project" and the recent ones open beside; `Ctrl+PageDown`, `Ctrl+PageUp` and `Ctrl+Shift+W` go on, back and close. The tabs of the last time open at the start; only the one in front is read then,
   the others when they are first shown.
3. **A block as a project** is the same folder seen from that block: the schema begins at it and nobody goes above it; the explorer, the chat and new blocks stay inside. Nothing is copied, a change there is a change of the project. Two tabs of one
   project read the same conversation.
4. **A ready block as a project** is laid into a folder of its own outside of every project, with what it works with (`shop::lay_alone`, the same laying that measures a block). It is only looked at: the worker refuses every change with a sentence that
   says so, the panels that write are not there, no program is built or run. "Take it into the project" stands over the schema and asks for the change in the project the tab was opened from.
5. **Another version or variant lays another folder**, so a tab shows what the library has now.

## Consequences

- Each open project costs the memory of its index. A tab that was not shown since the start costs nothing.
- The settings (theme, language, panels) are those of the window, not of a tab.
- A block alone cannot be built for itself: what it calls stands in the project, and the build is that of the project.
