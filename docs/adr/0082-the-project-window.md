# 0082 — The project window: the project's settings apart from the program's

Status: accepted

## Context

The settings window (ADR 0071) held the program's pages (appearance, schema, keys, the reference) and the AI of the
open project (connections, who works where, MCP) side by side. What else belongs to a project, its languages and the
commands that build, run and test it, was only in project.ksl and karkas.toml, edited by hand. A user asked for a
"Project" at the top with the AI and everything else about the project in one place.

Placing a new key in karkas.toml also put it after the comments that follow its section: `[test] command` written to a
file of `karkas init` (whose `[test]` holds only `# command = "pytest"`) landed 35 lines down, after the commented
examples of the models.

## Decision

- **The menu Project** between File and View, with the pages of the project window: About the project, Build, run
  and tests, AI connections, Who works where, MCP; then Open project.ksl, Open karkas.toml, Show project folder
  (moved from File). Disabled on the start page; a notes project has no Build page.
- **One window, two sets of pages.** The window of ADR 0071 shows the program's pages or the project's, by the page
  shown; each set remembers its last page. File (since ADR 0111: Karkas) → Settings, the gear and Ctrl+, open the program's pages; the status
  bar's AI and "Connections" open the project's. User-facing texts say "Project -> AI" where they said "Settings -> AI".
- **About the project**: name and idea, folder, languages (or "chosen by the code at the first build" for `lang auto`,
  ADR 0079), blocks, links and open tickets, the rules of project.ksl, and how the agents work with their state. It
  reads project.ksl; changing the card stays an edit of project.ksl (the menu opens it).
- **Build, run and tests**: `[project] build_command`, `run_command`, `[test] command`, and for C++ `build_dir` and
  `cmake_args`. A field is written when it loses the focus or on Enter, an empty one removes its key; the quiet line of
  each says what Karkas does when it is not set (`gui::command_fields`, from the language and whether the project has
  its own CMakeLists.txt). Projects in Python, JavaScript, Rust and Go have "Fill in the usual commands", the ones
  `karkas init` writes (`code::usual_commands`, now public).
- **Placement of a new key** (`core::set_config_value`): under the line that has it commented out, when that line is in
  the section's own paragraph; else after the section's last setting; else right under the header.

## Consequences

- The AI pages are where the project is; the settings of the program are fewer and apply to every project.
- Commands of other languages are set without opening karkas.toml; per-language generated tests (pytest, node:test,
  cargo test, go test) are a separate stage.
- `karkas-gui --project-settings` opens the window at the project's pages (headless checks).
