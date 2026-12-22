# 0093 — The designer, and agents switched off

Status: accepted, 2026-12-22 (amends SPEC 9.1, ADR 0092)

## Context

Agents check what they write by building it and running its tests. Nobody looks at it: a page whose title is 9 px light grey on white, a game
whose board leaves the window on a phone, a screen that stays black, all pass. The user asked for an agent that looks at the graphic result
after the work is done, by screenshots, and for a switch in the chat for the two agents that check the work, the tester and the designer, for
tasks that do not need them.

## Decision

1. **A role `designer`** (`templates/prompts/designer.txt`, tier `medium` by `[roles] designer`). It writes no file of the project. Its tools:
   `screenshot(width, height, wait_ms)`, `read_file`, `list_dir`, and `report(status, summary, defects)` with
   status ok | defects | unseen | failed and each defect as block, what and the screenshot it is seen on (`agents::DesignToolHost`).
   - A report needs a screenshot taken before it (failed: one that failed); a defect names a block with code and a screenshot of this look.
   - At most 8 screenshots a look; the prompt asks for 1280x800 and 390x844, 2 s after the start.
2. **What it looks at** (`build::shot_target`): `[design] screenshot_command` when set, a command with `{out}`, `{width}`, `{height}`,
   `{wait_ms}` that writes a PNG or JPEG of any program; else the page of a web project (its run target) in a headless browser of the machine:
   `[design] browser`, else Chromium, Chrome, Edge, Brave or Firefox where they are usually installed (`build::take_screenshot`). Nothing
   to look at is one line of the result ("designer: nothing to look at: ..."), no model runs.
3. **When.** At the end of a ticket whose work was done by a worker or the builder (not one given to a named agent), after the check of the
   whole project; at the end of `implement` that left nothing open. The screenshots stay in `.karkas/design/<ticket>/` (`implement`
   for the other), named `<look>-<n>-<w>x<h>.png`.
4. **What it found goes back.** The defects go to the builder in a small project, else to the worker of each block they name (difficulty S),
   with the task to correct the picture and keep the tests passing. Then the project is checked again and the designer looks again: at most
   two fixes, three looks. A fix that leaves the project broken ends the looks; the ticket's own check repairs it before it closes.
   What is left is said in the result ("designer: left after 2 fixes: ..."). Whether a ticket closes is still decided by the build and the tests.
5. **Pictures reach the model.** A tool result carries images (`models::ContentBlock::images`): image blocks for the Claude API, a user message
   with data URLs after the tool messages for OpenAI-compatible APIs, a line `[image] <path>` in an MCP turn and image content in the answer of
   `kk_agent_next`/`kk_agent_act` for files under `.karkas/design/` of the project. A model that sees no picture reports `unseen`
   ("designer: the model did not see the screenshots"); Karkas Hub's tier takes no pictures, the designer is skipped there.
6. **Switches.** `[agents] tester = false` and `[agents] designer = false` in karkas.toml, so the CLI and the GUI follow the same switch. In the
   chat: menu (sliders) → Agents → Tester / Designer; an agent switched off shows as a chip by the input ("Without the designer", "Without the
   tester and the designer"); a click on it switches them on.
   - The tester switched off writes no new test: no tests of new invariants of a ticket, no behaviour test of an imported feature, no
     contract or integration tests in `implement` (the worker implements the card without them). The project's existing tests still run
     and decide. A request given to `/tester` by name still runs it.
   - The designer switched off: no screenshots, no look.

## Deviation from the spec

SPEC 9.1 has five roles; this adds a sixth, which reads code and writes none, as the navigator does. `[roles]` and `[limits] max_steps_designer`
(12) are new keys of karkas.toml.

## Consequences

- Tests use the designer switched off (`test::test_config`), a browser of the machine would take part in them; the designer's own tests
  use a screenshot command that writes the head of a PNG.
- Checked by hand on Linux with Chromium and Firefox headless, and through MCP on a page with a title of 9 px #eee: the designer saw it,
  the builder corrected the stylesheet, the second look was in order.
- The designer judges a still picture: no clicks, no keys. A game after its start is seen by a longer `wait_ms` or by a `screenshot_command`
  that drives the program.
- The look costs a model run with pictures per ticket of a page (two to three images of 1280x800 and 390x844 each look).
- In the tree of blocks (ADR 0094): the screenshots are the leaf `build.screenshot`, the tools of the designer are in `agents.tools`, the looks and
  fixes are the step `agents.engine.designer`, called by `agents.engine.ticket` (changes C-0012, C-0013).
