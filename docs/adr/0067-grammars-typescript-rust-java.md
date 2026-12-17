# 0067 — Tree-sitter grammars for TypeScript, Rust and Java

Status: accepted (branch nightly)

## Context

Outside C and C++, facts come from the lexical analysis (ADR 0051): masked text and rules per language. It is
good for most languages but guesses at nesting, visibility and calls where a grammar knows them. TypeScript,
Rust and Java are the most common languages of projects imported into Karkas after C++ and Python.

## Decision

- **New dependencies** (fetched by CMake, pinned by SHA-256, MIT licensed, built into one static library
  `kk_ts_more` without Karkas warnings):
  - tree-sitter-typescript v0.23.2 (`typescript` and `tsx` grammars),
    `2c4ce711ae8d1218a3b2f899189298159d672870b5b34dff5d937bed2f3e8983`;
  - tree-sitter-rust v0.24.2, `061e90a539a55a6aa65dceb0ad6425c50ab1a6e3e6d4ba430e2795ed4550f10e`;
  - tree-sitter-java v0.23.5, `cb199e0faae4b2c08425f88cbb51c1a9319612e7b96315a174a624db9bf3d9f0`.
  They use the tree-sitter runtime Karkas already has (ABI 14 and 15).
- **Our own tag queries** (in `libs/code/src/tags.cpp`, not the grammars' `tags.scm`): `@def.<kind>` with
  `@name`, `@ref.call`, `@ref.import` and Rust's `@ref.mod`. The code around them finds the owner (class,
  interface, impl, trait), the parameters (without `self`), and the visibility the lexical analysis defines:
  `export` and export lists / `module.exports` (TypeScript; class members unless private, protected or `#`),
  `pub` and trait members (Rust), `public` and interface members (Java), a Java `static main` as the entry.
- `analyze_tags` returns `index::FileFacts` like the lexical analysis; the analyzer uses it for these three
  languages (`.tsx` with the TSX grammar) and the lexical analysis for every other one, and as the fallback.
  The analyzer's version includes the grammars, so cached facts are redone.
- Tests: the lexical tests' programs give the same facts through the grammars, plus calls, interface
  members and TSX.

Later: the measured comparison of both analyses on open projects (the plan's K3 criterion), JavaScript by
its own grammar, and more languages by demand.
