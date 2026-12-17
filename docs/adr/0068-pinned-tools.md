# 0068 — Pinned tools: a project command the agents of a block may run

Status: accepted (branch nightly)

## Context

A pin (ADR 0059) tells the agents of a block what to do, but cannot give them a new ability. Some
instructions need one during development: "make 3D models only through the MeshForge API" means calling a
service and saving a file, which a worker cannot do with read, write, build and test. Giving agents a
general shell is out of the question (sandbox, ADR on agent rights).

## Decision

- A pin may name a **tool**: `tool tools/gen_model.sh` (a path relative to the project). `karkas pin add
  <block> "<text>" --tool <path>` checks it exists and is executable.
- A **worker** of a block whose pins (its own and the nested ones above) name tools gets the tool
  `run_tool {tool, args}`. Only the pinned commands run: in the project folder, with the cleaned environment
  of agent processes (no variables named like keys, tokens or passwords), for at most 2 minutes, with the
  output cut at 64 KiB. Without pinned tools the worker has no `run_tool`.
- The pinned section of the agent's context names the tool next to its pin.
- **W13** in `karkas check`: a pinned tool that is not an executable file inside the project.
- The command is the people's choice, not the agent's: it can do what any project script can (call a
  service with its own configuration, write files). Its secrets belong in its own configuration, not in the
  environment of agents.

Later: tools for navigators and testers when a case needs them; a per-tool timeout.
