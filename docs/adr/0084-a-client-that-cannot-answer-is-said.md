# 0084 — A client that cannot answer is said at once, and what a real Windows showed

Status: accepted

## Context

A site project on Windows 11 (mode `mcp`, the agents on Antigravity, OpenCode connected too) waited for its AI without
end. The human stopped T-0003 twice. Until then the Windows port had been tested under wine only (ADR 0046). Found in
the logs, and by the whole test suite run on that machine:

1. **The client's configuration named a program that was not there.** `karkas-gui.exe` wrote `"command": "karkas"` into
   the configurations of Antigravity and OpenCode: it looked for the CLI on PATH only, while the package has
   `karkas.exe` next to it and puts nothing on PATH. The clients could not start the MCP server, so their sessions had
   no `kk_agent_next` and `kk_agent_act`. `karkas ai` and the GUI still said "connected": the entry was there.
2. **A session that ended without an answer looked like silence.** Antigravity said that the tools were missing and
   exited with 0, twice. The launcher counted only a non-zero exit as a failure, so the turn went on waiting for
   `mcp_wait_s` (30 minutes), and the client's own words stayed in a log file.
3. **A client outside PATH was not found.** OpenCode was installed with npm under fnm, whose folder is on the PATH of a
   shell, not of a program started from the desktop. Nothing could be launched and only karkas.log said so.
4. **`[test] command = "build/pass"` did not run.** cmd.exe reads it as the program `build` with the switch `/pass`.
   The same holds for `run_command` and `build_command`.
5. **The file watcher never stopped.** `Watcher::stop` cancelled its reads and waited with `GetOverlappedResult`, but the
   end of a read on these handles goes to their completion port: on Windows the call did not return (wine did). It runs
   when the window closes or changes its project.
6. **A program with probes never ended.** `~Recorder` of karkas_probe.hpp runs at exit and waits for the recorder's
   thread. The thread printed its first number then; MinGW's printf registers an atexit handler at the first one, and
   the C runtime holds the lock for that while it runs the exit handlers: neither went on. Every test that recorded a
   probe under Karkas (KARKAS_PROBE_DIR is set) ended by its timeout, and its block stayed "implemented".
7. **Tests that did not run passed.** The generated CMake picks the contract tests of a block with the doctest filter
   `-sf=*/tests/contract/*`. With ccache and CCACHE_BASEDIR the name of a source file has backslashes there: the filter
   matched nothing, doctest ran 0 cases and returned 0, and Karkas reported a good build.
8. **Errors said too little.** The project's folder was cut from paths with backslashes while compilers write slashes; a
   program that still ran could not be linked again and the agent read "ld returned 1 exit status" only.
9. **A network that was away for a moment ended the run.** With the entries repaired, Antigravity worked on T-0003 until
   its server could not be reached ("no such host"). The second session started within a second, failed with other
   words ("you must specify a valid model"), and the turn waited for `mcp_wait_s` again.

The tests of the launcher were compiled for Linux only, so none of them could show 1 to 3. 6 and 7 show only where a
project is built with a native toolchain (label `slow`).

## Decision

1. **One way to find the CLI**: `core::karkas_cli()` is the running program if it is `karkas`, else the one next to it,
   else the one on PATH, else nothing. The configuration writer, the launcher and the GUI's chat use it. A connection
   made without it carries a warning.
2. **One way to find a client**: `core::find_installed()` looks on PATH, then in the folders where installers put
   programs (npm, fnm, Volta, pnpm, Bun, WinGet, Scoop, `~/.local/bin`, the clients' own). The client is started by its
   full path with its folder first on PATH, because an npm `.cmd` calls `node` by name.
3. **An entry is connected only if its command can start.** `DiscoveredClient::dead_command` holds the one that cannot;
   `karkas ai` marks it `[DEAD ]`, the GUI shows the client as not connected, and the health check names the file, the
   command and `karkas ai connect <client>`. OpenCode's `~/.config/opencode` and its nested `mcp.servers` are read too.
4. **A run repairs its own entries.** Before a run in mode `mcp` `llm::repair_mcp_entries` writes the found CLI into the
   entries that name this project and cannot start. Only the command changes. Entries of other projects, files with
   comments and entries that work are left alone; each repair is logged.
5. **A turn ends when nobody will answer it.** After two sessions of a run ended on the same turn, with any exit code,
   the turn fails with the client's last words and the next step. A client that cannot be started is said once, at
   once. A session that has not taken its turn after 120 s is said once, and the run goes on.
6. **Programs in a command line get backslashes on Windows** (`runner::cmd_exe_command`, used by `shell_argv` and the
   run target). Arguments and quoted paths stay; karkas.toml keeps one spelling for every system.
7. **The watcher collects the ends of its cancelled reads from its port**, for 2 s at most after the last one. A buffer
   whose read did not end is not freed.
8. **The recorder prints a number before it starts its thread**, so the handler is registered by then. `karkas gen probe`
   brings it to an existing project. The filters take either slash (`*?tests?contract?*`). Paths are made relative with
   either slash, and the linker's "cannot open output file" is an error line.
9. **A lost connection is waited for.** When a session's stderr says that there is no connection
   (`RunLauncher::network_lost`), the next one starts after `network_wait_s` (20 s), up to `network_tries` (6) times in a
   row; these do not count as the client's failures, whatever words the later ones use. Then the run stops and names the
   network. A session that answered a turn starts the count anew.
10. **The launcher is tested on Windows too**, with stand-in clients written as `.cmd` files.

## Consequences

- The case above costs two short sessions instead of 30 minutes, and the ticket says why. With an entry that can be
  repaired it does not happen.
- Karkas now edits a client's configuration without being asked, in this one case: its own entry, for this project,
  with a command that does not exist. A moved package is the usual cause.
- A client's first answer may take more than a minute and is still waited for.
- A command line that relied on cmd.exe splitting `dir/switch` without a space changes its meaning; `dir /switch` does
  not.
