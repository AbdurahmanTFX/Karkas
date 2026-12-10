# Karkas notes project: how to work here

This is a **notes** project (`lang notes` in `project.ksl`, ADR 0038/0039): a knowledge base of plain-text/Markdown notes organized into topics and connected by wikilinks `[[name]]` (`-ref->` edges). Nothing is compiled or built.

## Structure
- Each note is a `.txt` or `.md` file mapped to a `kind note` block in `blocks/<id>/block.ksl`; folders map to `kind group` (topic) blocks.
- Links between notes come from `[[target]]` references in the note text and appear as `ref` edges in the graph.

## Navigation & search
- `kk_overview`: top-level topics and cross-topic links.
- `kk_view <block>`: topic children and links, or a note's card and incoming/outgoing references.
- `kk_search "<words>"` / `kk_locate "<words>"`: full-text search across note titles, cards, and note file contents.
- `kk_neighbors <block>`, `kk_path <a> <b>`, `kk_dependents <block>`: traverse the `[[name]]` reference graph.
- `kk_check`: verify all cards and note links (`0 errors`).

## Editing notes & proposals
- Propose structured edits to notes as proposals (`N-NNNN`) or card changes (`kk_propose_change`) when changing topic structure; do not silently rewrite unrelated notes.
- Keep `[[name]]` links valid when renaming or reorganizing notes.
- Answer the user in the language they write in.
