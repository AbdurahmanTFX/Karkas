Karkas — an IDE where the project is a tree of blocks: each block has a card, AI agents write the code inside.

This package is the application: karkas-gui (the window) and karkas (the command line it runs for the
chat, the run panel and the MCP server). Both must stay in one folder.

Linux
  Run in place:         ./bin/karkas-gui
  Install for yourself: ./install.sh            (into ~/.local, with a menu entry and the icon)
  Install for everyone: sudo PREFIX=/usr/local ./install.sh
  Remove:               ./uninstall.sh          (the same PREFIX)
  Needs: glibc 2.38 or newer, libcurl, SQLite 3 (with FTS5), OpenGL 3.3.

Windows
  Run karkas-gui.exe. Keep karkas.exe next to it.

The agents work with any AI: an API key, a local server (Ollama, LM Studio, llama.cpp) or a connected client
(Claude Code, Cursor, Codex CLI and others). The window finds what this computer has: Project → AI connections.
The schema, its checks, the library of ready blocks and the search in them need no AI.

The manual is in the window: Help → Reference.

https://github.com/AbdurahmanTFX/Karkas · License: GNU AGPL-3.0 (LICENSE)
