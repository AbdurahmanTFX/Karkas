# 0070 — `karkas gen ci`: Karkas checks in GitHub Actions

Status: accepted (branch nightly)

## Context

`karkas check --base <ref> --format markdown --fail-on new` (ADR 0054) was made for pull requests, but each
project had to write its own CI around it and install karkas there.

## Decision

- `karkas gen ci [--version X] [--force]` writes `.github/workflows/karkas.yml` (template
  `templates/target/github_karkas.yml`; an existing workflow is kept without `--force`):
  - installs the karkas CLI release of the version (default: the karkas that writes it) from the public
    releases, checked against the release's `SHA256SUMS.txt`;
  - on a pull request: `karkas check --base origin/<base> --format markdown --fail-on new`, written to the run
    summary and as a comment on the pull request (edited on later runs; a fork's read-only token leaves the
    summary only); it fails on new errors only;
  - on a push to `main`: `karkas check`.
- The workflow is plain text the project owns: changed freely after it is written.

## Consequences

- One command gives a project the same checks in CI as locally; the release is pinned and verified.
