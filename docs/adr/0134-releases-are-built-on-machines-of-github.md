# 0134: The packages of a release are built and tested on machines of GitHub

Date: 2027-01-03. Status: accepted. Extends ADR 0046 (the packages of both systems) and ADR 0074 (the build on Windows itself).

## Why

A release was built on one laptop: three to four hours of two cores for the tests, the cross build for Windows and four packages. The Windows programs were only tried under wine, which has no git, cmake,
python or node, so the tests that need them never ran for Windows. On 2027-01-03 the cross build found two faults of the program that Linux hides; what wine hides nobody could say.

## Decision

1. **A tag `vX.Y.Z` starts the workflow `Release`** (`.github/workflows/release.yml`): Linux and Windows are built at the same time, each on a machine of its own that is thrown away afterwards. Each builds
   the program with its tests, runs all of them, and only then the packages. Windows is a real one, with the compiler of MSYS2 UCRT64 (presets `windows-native` and `package-windows-native`).
2. **The result is a draft.** When both are green, the four packages and `SHA256SUMS.txt` lie in a draft release nobody but the owner sees. A person writes the notes and publishes it. The workflow publishes nothing.
3. **It may be tried without a release**: by hand, or by a push to the branch `try-release`. Everything runs but the draft; the packages can be downloaded from the run.
4. **It holds what the README promises**: no Linux program needs more than glibc 2.38, or the run fails.
5. **Nothing of others is taken by a name that can move**: the actions are named by their commit. Only the job that makes the draft may write to the repository, and it runs no code of a build.

## Consequences

- The laptop is free during a release. A cache of compiled files makes the second run shorter than the first.
- The cross build stays: it is how a fault of Windows is looked at on Linux.
- The packages of Windows come from another compiler than those of the cross build, GCC of MSYS2 with the runtime UCRT, which Windows 10 and newer has.
