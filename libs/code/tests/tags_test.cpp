#include <doctest/doctest.h>

#include "kk/code/analyzer.hpp"
#include "kk/code/tags.hpp"
#include "kk/core/lang.hpp"

using namespace kk;

namespace {

index::FileFacts facts(const char* lang, std::string_view text, std::string_view file = {}) {
  const auto* l = core::language_by_id(lang);
  REQUIRE(l != nullptr);
  auto f = code::analyze_tags(*l, text, false, file);
  REQUIRE_MESSAGE(f.has_value(), "no grammar facts for ", lang);
  return *f;
}

const index::SymbolFact* sym(const index::FileFacts& f, std::string_view name, std::string_view scope = "~") {
  for (const auto& s : f.symbols) {
    if (s.name == name && (scope == "~" || s.scope == scope)) return &s;
  }
  return nullptr;
}

bool has_ref(const index::FileFacts& f, std::string_view kind, std::string_view target) {
  for (const auto& r : f.refs) {
    if (r.kind == kind && r.target == target) return true;
  }
  return false;
}

}  // namespace

// The same programs as the lexical tests: the grammars must say at least as much (docs/adr/0067).
TEST_CASE("tags: Rust pub items, impl blocks, trait impls, use and mod") {
  auto f = facts("rust", R"(use crate::dsp::chain::Chain;
use std::fmt;
mod ring;

pub struct Mixer { tracks: usize }

pub trait Source {
    fn read(&mut self, buf: &mut [f32]) -> usize;
}

impl Mixer {
    pub fn new(tracks: usize) -> Self { Mixer { tracks } }
    pub fn set_gain(&mut self, track: usize, gain: f32) {}
    fn clamp(&self, x: f32) -> f32 { x }
}

impl fmt::Display for Mixer {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result { Ok(()) }
}

fn main() { let m = Mixer::new(2); helper(); }
)");
  REQUIRE(sym(f, "new") != nullptr);
  CHECK(sym(f, "new")->scope == "Mixer");
  CHECK(sym(f, "new")->kind == "method");
  CHECK(sym(f, "new")->exported);
  CHECK(sym(f, "set_gain")->params == 2);
  CHECK_FALSE(sym(f, "clamp")->exported);
  CHECK(sym(f, "fmt")->exported);  // a trait's method
  CHECK(sym(f, "read")->exported);
  CHECK(sym(f, "read")->params == 1);
  CHECK(sym(f, "Source")->kind == "class");
  CHECK(sym(f, "Mixer")->kind == "struct");
  CHECK(sym(f, "main", "") != nullptr);
  CHECK(has_ref(f, "import", "crate::dsp::chain::Chain"));
  CHECK(has_ref(f, "import", "mod ring"));
  CHECK(has_ref(f, "call", "new"));
  CHECK(has_ref(f, "call", "helper"));
}

TEST_CASE("tags: Java classes, visibility, the entry and imports") {
  auto j = facts("java", R"(package audio.mix;

import audio.ring.Ring;
import java.util.*;

public class Mixer {
    private int tracks;
    public Mixer(int n) { tracks = n; }
    public void setGain(int track, float gain) {
        return;
    }
    private static int clamp(int x) { return Math.max(0, x); }
    public static void main(String[] args) { new Mixer(2).setGain(0, 1f); }
}

interface Source { int read(float[] buf); }
)");
  REQUIRE(sym(j, "setGain") != nullptr);
  CHECK(sym(j, "setGain")->scope == "Mixer");
  CHECK(sym(j, "setGain")->exported);
  CHECK(sym(j, "setGain")->params == 2);
  CHECK_FALSE(sym(j, "clamp")->exported);
  CHECK(sym(j, "main", "") != nullptr);
  CHECK(sym(j, "read")->exported);  // an interface's method
  CHECK(has_ref(j, "import", "audio.ring.Ring"));
  CHECK(has_ref(j, "import", "java.util.*"));
  CHECK(has_ref(j, "call", "setGain"));
  CHECK(has_ref(j, "call", "Mixer"));
}

TEST_CASE("tags: TypeScript exports, classes, arrow functions and imports") {
  auto ts = facts("typescript", R"(import { ring } from './ring';
const fs = require('fs');
export interface Frame { len: number }
export type Gain = number;
enum Mode { A, B }
export function mix(a: Frame, b: Frame): Frame { return ring(a); }
function helper() {}
export const scale = (x: number, k: number) => x * k;
export class Bus {
  private level: number = 0;
  gain(v: number): number { return v; }
  private reset(): void {}
  #secret() {}
}
export { helper };
)");
  REQUIRE(sym(ts, "mix") != nullptr);
  CHECK(sym(ts, "mix")->exported);
  CHECK(sym(ts, "mix")->params == 2);
  CHECK(sym(ts, "helper")->exported);  // export { helper }
  CHECK(sym(ts, "scale")->exported);
  CHECK(sym(ts, "scale")->params == 2);
  CHECK(sym(ts, "Frame")->kind == "class");
  CHECK(sym(ts, "Gain")->kind == "alias");
  CHECK_FALSE(sym(ts, "Mode")->exported);
  REQUIRE(sym(ts, "gain") != nullptr);
  CHECK(sym(ts, "gain")->scope == "Bus");
  CHECK(sym(ts, "gain")->exported);
  CHECK_FALSE(sym(ts, "reset")->exported);
  CHECK_FALSE(sym(ts, "#secret")->exported);
  CHECK(has_ref(ts, "import", "./ring"));
  CHECK(has_ref(ts, "import", "fs"));
  CHECK(has_ref(ts, "call", "ring"));
  // TSX goes to its own grammar.
  auto tsx = facts("typescript", "export function View(p: Props) { return <div>{p.x}</div>; }\n", "view.tsx");
  CHECK(sym(tsx, "View")->exported);
}

TEST_CASE("tags: languages without a grammar here stay with the lexical analysis") {
  const auto* py = core::language_by_id("python");
  REQUIRE(py != nullptr);
  CHECK_FALSE(code::analyze_tags(*py, "def f(): pass\n").has_value());
  CHECK_FALSE(code::tags_version().empty());
}
