# 0054 — karkas check against a base commit; a GitHub Action with a pull request comment

Status: accepted (extends 4.6 checks, 8.2 drift)

## Context

`karkas check` reports every issue of the tree. In a pull request that is the wrong question: an imported
project carries a hundred warnings, and a reviewer needs what this change brought and what it did to the
schema. Tools that check code against an architecture model in CI (erode with LikeC4 or Structurizr models)
ask a model to judge the diff. Karkas's checks are deterministic, so the same comparison needs no model and
costs only the runner's time.

## Decision

- `karkas check --base <ref>` checks the working tree and the project as `<ref>` has it, and compares them:
  `core::compare_issues` (new, fixed, still there) and `core::compare_schemas` (blocks added and removed,
  card lines lost and gained without comments and hist lines, links added and removed).
- Issues match by code, severity, block, message and file, not by line or column: a line moves when the code
  above it changes. Each issue counts, so a second one of the same kind is new.
- The base is written into a temporary folder with `git read-tree` and `git checkout-index` under a
  `GIT_INDEX_FILE` of its own: the repository's index, working tree and worktree list are not touched, and the
  folder is removed before karkas exits. A base without project.ksl (the project came with the change) has no
  blocks and no issues. Both trees are checked the same way (index update, then its issues).
- `--format markdown` gives the pull request comment (`core::check_markdown`): the marker line
  `<!-- karkas-check -->`, a title with the counts, the new and fixed issues (errors first), the schema changes
  with the card lines as a diff, the issues still there folded; lists are cut at a few dozen lines. Messages
  are escaped as text (`Result<T>` is not a tag). Without `--base` it reports the issues of the tree.
- `--fail-on any|new|none`: exit 1 on any error (the default, as before), only on errors the change brought
  (with `--base`), or never.
- `action.yml` at the root of the repository is a composite action: it downloads the release's
  `karkas-cli-*-linux-x86_64.tar.gz` (checked against SHA256SUMS.txt; `version: source` builds it), fetches the
  base commit into a shallow checkout, runs `karkas check --format markdown --base <the pull request's base>`,
  writes the job summary, creates or updates the one comment that starts with the marker, and fails by
  `fail-on` (default `new`) after the comment is written.

## Consequences

- The base is checked from scratch: on this repository about 20 s, more on a large imported project.
- A release before this change has no `--base`: the action says so and stops; until a release has it,
  `version: source` builds the command line from the action's commit.
- A fork's pull request gets a read-only token: the report stays in the job summary, the comment step warns.
