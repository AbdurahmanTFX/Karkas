# Karkas check in pull requests (GitHub Action)

`karkas check --base <commit>` compares the project with a commit: the issues the change brought, the ones
it fixed and what it did to the schema — blocks added and removed, card lines, links. The checks are the
usual ones (the KSL checks of the cards and drift D01–D12 of the code against them); no model is involved,
so a run costs only the runner's minutes.

The action in this repository runs it on a pull request, puts the report into the job summary and into one
comment of the pull request (updated on every push), and fails the job when the change brings an error.

```yaml
# .github/workflows/karkas.yml
name: karkas
on: pull_request
permissions:
  contents: read
  pull-requests: write   # the comment
jobs:
  check:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v4
      - uses: AbdurahmanTFX/Karkas@v0.4.1
        # with:
        #   path: .          # the project's folder (with project.ksl)
        #   fail-on: new     # new | any | none
        #   comment: true
        #   drift: true      # false: only the cards
```

To try a branch, build its command line on the runner (several minutes): `uses: AbdurahmanTFX/Karkas@nightly`
with `version: source`.

The comment:

````markdown
### Karkas check: 1 new error

Compared with `5c1e2a90d4`: 14 blocks; now 1 error and 6 warnings, before 0 errors and 5 warnings.

#### New in this change
- **E D02** `dsp.mix` includes io.reader api without link · `blocks/dsp/mix/impl/mix.cpp:12`

#### Schema
- added `dsp.limiter` (leaf): clip-safe limiter
- changed `dsp.mix`
  ```diff
  + call    dsp.limiter:apply
  ```
- links added: `call dsp.mix -> dsp.limiter:apply`
````

## Inputs

| input | default | |
|---|---|---|
| `path` | `.` | the project's folder in the repository |
| `base` | the pull request's base, or the commit before a push | the commit to compare with |
| `fail-on` | `new` | `new`: errors this change brought; `any`: any error; `none`: never fail |
| `comment` | `true` | comment on the pull request (needs `pull-requests: write`) |
| `drift` | `true` | `false` runs only the KSL checks of the cards |
| `version` | the tag the action is used at, else `latest` | a release tag, `latest`, or `source` (build from the action's commit, several minutes) |
| `token` | `github.token` | for the release download and the comment |

Outputs: `report` (the path of the Markdown report) and `exit-code`.

The action runs on Linux x86_64 runners. A pull request from a fork gets a read-only token: the report is
in the job summary, and the comment step only warns.

## What leaves your repository

Nothing goes to the author of Karkas. The check runs on the runner of your own job, asks no model and sends no statistics. The token does two
things: it downloads the release of Karkas from GitHub and writes the comment on the pull request. It is your job's own `github.token`, which
ends with the job; `permissions` above gives it no more than that.

## Locally

The same comparison before a push:

```sh
karkas check --base origin/main            # new and fixed issues, schema changes
karkas check --base origin/main --fail-on new   # exit 1 only for errors this branch brought
karkas check --format markdown --base origin/main > report.md
```

The base is checked out into a temporary folder through an index file of its own: the repository's index,
working tree and worktrees are not touched. Issues match by code, block, message and file, not by line, so
code that only moved is not reported as new (ADR 0054).
