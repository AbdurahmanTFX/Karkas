#include <doctest/doctest.h>

#include <chrono>
#include <algorithm>
#include <fmt/format.h>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <vector>

#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/lexical.hpp"
#include "kk/base/text.hpp"
#include "kk/project/lang.hpp"

using namespace kk;

namespace {

analysis::FileFacts facts(const char* lang, std::string_view text, bool iface = false) {
  const auto* l = project::language_by_id(lang);
  REQUIRE(l != nullptr);
  return analysis::analyze_lexical(*l, text, iface);
}

const analysis::SymbolFact* sym(const analysis::FileFacts& f, std::string_view name, std::string_view scope = "~") {
  for (const auto& s : f.symbols) {
    if (s.name == name && (scope == "~" || s.scope == scope)) return &s;
  }
  return nullptr;
}

bool has_ref(const analysis::FileFacts& f, std::string_view kind, std::string_view target) {
  return std::any_of(f.refs.begin(), f.refs.end(), [&](const analysis::RefFact& r) { return r.kind == kind && r.target == target; });
}

std::vector<std::string> resolve(const char* lang, const std::string& from, const std::string& target, const std::vector<std::string>& files) {
  analysis::PathIndex idx(files);
  return analysis::resolve_import(*project::language_by_id(lang), from, target, idx);
}

}  // namespace

TEST_CASE("lexical: masking keeps lines, drops comments and string contents (ADR 0051)") {
  const auto* py = project::language_by_id("python");
  auto m = analysis::mask_code(*py, "x = 'a # b'  # c\ns = \"\"\"doc\ndef f():\"\"\"\n", true);
  CHECK(m.find("# c") == std::string::npos);
  CHECK(m.find("def f") == std::string::npos);
  CHECK(std::count(m.begin(), m.end(), '\n') == 3);
  const auto* sh = project::language_by_id("bash");
  auto s = analysis::mask_code(*sh, "echo $# x # note\ncat <<EOF\nfoo() {\nEOF\nbar\n", true);
  CHECK(s.find("$#") != std::string::npos);  // '#' inside a word is no comment
  CHECK(s.find("note") == std::string::npos);
  CHECK(s.find("foo()") == std::string::npos);  // heredoc body
  CHECK(s.find("bar") != std::string::npos);
  const auto* lua = project::language_by_id("lua");
  auto l = analysis::mask_code(*lua, "--[[ function a() end ]]\nlocal s = [[function b()]]\nfunction c() end\n", true);
  CHECK(l.find("function a") == std::string::npos);
  CHECK(l.find("function b") == std::string::npos);
  CHECK(l.find("function c") != std::string::npos);
}

TEST_CASE("lexical: a text without its strings, and the values that stand in them (ADR 0099)") {
  const auto values = [](const std::string& text, const analysis::CodeParts& p) {
    std::vector<std::string> out;
    for (const auto& [from, to] : p.values) out.push_back(text.substr(from, to - from));
    return out;
  };
  const std::string js = "s = `a ${b ? `c ${d}` : 'e'} f`; // `${g}`\nt = '${h}'\n";
  const auto p = analysis::code_parts(*project::language_by_id("javascript"), js);
  CHECK(p.code == "s = `" + std::string(25, ' ') + "`;" + std::string(10, ' ') + "\nt = '    '\n");
  CHECK(values(js, p) == std::vector<std::string>{"b ? `c ${d}` : 'e'"});  // the one in it is named when this one is asked about
  const std::string py = "x = f\"{n:>{w}} {{no}}\" + rb'{no}'\ny = f\"\"\"{a}\n {b!r}\"\"\"\n";
  const auto q = analysis::code_parts(*project::language_by_id("python"), py);
  CHECK(q.code == "x = f\"" + std::string(15, ' ') + "\" + rb'    '\ny = f\"\"\"   \n      \"\"\"\n");
  CHECK(values(py, q) == std::vector<std::string>{"n", "a", "b"});
  // A language that writes no values into its strings.
  const std::string c = "auto s = \"${a}\";  // b\n";
  const auto r = analysis::code_parts(*project::language_by_id("cpp"), c);
  CHECK(r.code == analysis::mask_code(*project::language_by_id("cpp"), c, true));
  CHECK(r.values.empty());
}

TEST_CASE("lexical: a quote in a regular expression of JavaScript opens no string (T-0029)") {
  const auto left = [](const std::string& text) { return analysis::code_parts(*project::language_by_id("javascript"), text).code; };
  const std::string next = "\nexport const b = 'x';\n";
  for (const std::string re : {R"(/`/g)", R"(/[&`]/g)", R"(/`([^`]+)`/g)", R"(/"/g)", R"(/[/"]/)", R"(/\/*$/)", R"(/\/\//)", R"(/'/)"}) {
    const auto code = left("const a = s.replace(" + re + ", '~');" + next);
    CHECK_MESSAGE(code == "const a = s.replace(/" + std::string(re.find_last_of('/') - 1, ' ') + re.substr(re.find_last_of('/')) + ", ' ');\nexport const b = ' ';\n", re);
  }
  CHECK(left("const t = `<p>${String(x).replace(/\"/g, '&quot;')}</p>`;" + next) == "const t = `" + std::string(43, ' ') + "`;\nexport const b = ' ';\n");
  CHECK(left("const t = `${a /* it's ` */ + b // don't\n}`;" + next).ends_with("}`;\nexport const b = ' ';\n") == false);
  CHECK(left("const t = `${a /* it's ` */ + b // don't\n}`;" + next).ends_with("`;\nexport const b = ' ';\n"));
  // Divided by, and the tags of a page, are none.
  CHECK(left("x = a / 2; y = 'p' / b;") == "x = a / 2; y = ' ' / b;");
  CHECK(left("x = f(1) / 2 + g[0] / 'q';") == "x = f(1) / 2 + g[0] / ' ';");
  CHECK(left("x = i++ / 2 + 'q/';") == "x = i++ / 2 + '  ';");
  CHECK(left("return <a b='c' /> || <b>{x}</b>;\nconst s = 'q';") == "return <a b=' ' /> || <b>{x}</b>;\nconst s = ' ';");
  CHECK(left("return /'/.test(x) ? 'a' : b;") == "return / /.test(x) ? ' ' : b;");
  CHECK(left("x = a.of / 2 + 'q/';") == "x = a.of / 2 + '  ';");
  // A name and the words of a page may be in any language.
  CHECK(left("x = ш / f('q') + g('r') / 2;") == "x = ш / f(' ') + g(' ') / 2;");
  CHECK(left("return <p>Вход / Выход {f('q')}</p>;") == "return <p>Вход / Выход {f(' ')}</p>;");
  // In TypeScript "!" behind a value says that it is there.
  const auto typed = [](const std::string& text) { return analysis::code_parts(*project::language_by_id("typescript"), text).code; };
  CHECK(typed("x = a[0]! / f('q') + g('r') / 2;") == "x = a[0]! / f(' ') + g(' ') / 2;");
  CHECK(typed("x = a! / f('q') + g('r') / 2;") == "x = a! / f(' ') + g(' ') / 2;");
  CHECK(typed("if (!/'/.test(x) && !!/\"/.test(y)) f('q');") == "if (!/ /.test(x) && !!/ /.test(y)) f(' ');");
  CHECK(typed("return!/'/.test(x);") == "return!/ /.test(x);");
  CHECK(left("return!/'/.test(x);") == "return!/ /.test(x);");
}

// A string that says each character as it is: a quote, a backslash and the end of a line too.
TEST_CASE("lexical: a raw string ends where it says so (T-0032)") {
  const auto code = [](const char* lang, std::string text) {
    const auto& l = *project::language_by_id(lang);
    const auto plain = analysis::mask_code(l, text, true);
    CHECK(plain.size() == text.size());
    CHECK(std::ranges::count(plain, '\n') == std::ranges::count(text, '\n'));
    CHECK(analysis::mask_code(l, text, false) == text);  // no comment stands in it
    CHECK(analysis::code_parts(l, text).code == plain);
    return base::join(base::split_ws(plain), " ");
  };
  CHECK(code("cpp", "auto s = R\"(\nsystem(1) // a \" b\n)\"; f();\n").ends_with("\"; f();"));
  CHECK(code("cpp", "auto s = u8R\"x(\nsystem(1)\n)\"\n\\)x\"; f();\n").ends_with("\"; f();"));
  CHECK(code("cpp", "auto s = LR\"(\nsystem(1))\", t = BAR\"x\"; f();\n").ends_with("f();"));
  CHECK(code("rust", "let s = r#\"\nsystem(1) \" \\\n\"#; f();\n").ends_with("; f();"));
  CHECK(code("rust", "let s = br\"system\\\"; f();\n").ends_with("\"; f();"));
  CHECK(code("csharp", "var s = @\"\nsystem(1) \"\"a\"\" \\\"; F();\n").ends_with("\"; F();"));
  CHECK(code("go", "s := `\nsystem(1) \\`; f()\n").ends_with("`; f()"));
  CHECK(code("swift", "let s = #\"system \" \\ \"#; f()\n").ends_with("; f()"));
  // Nothing of it where the letter belongs to a name, or the string is an ordinary one.
  const auto& cpp = *project::language_by_id("cpp");
  CHECK(base::contains(analysis::mask_code(cpp, "auto s = BAR\"(a\"; f(); // )\"\n", true), "; f();"));
  CHECK(base::contains(analysis::mask_code(cpp, "auto s = R\"never closed;\nf();\n", true), "f();"));
  const std::string sharp = "var s = $@\"a\n{F(1)} \"\"{G(2)}\"\" \\\"; H();\n";
  std::string values;
  for (const auto& [from, to] : analysis::code_parts(*project::language_by_id("csharp"), sharp).values) values += sharp.substr(from, to - from) + " ";
  CHECK(values == "F(1) G(2) ");
}

TEST_CASE("lexical: a text that opens values and closes none is read in no time (T-0029)") {
  const auto started = std::chrono::steady_clock::now();
  for (const auto& [id, open] : {std::pair{"javascript", "`${"}, {"typescript", "`${"}, {"bash", "\"$("}, {"ruby", "\"#{"}}) {
    std::string text;
    for (int i = 0; i < 20000; ++i) text += open;
    CHECK_MESSAGE(analysis::code_parts(*project::language_by_id(id), text).code.size() == text.size(), id);
  }
  CHECK(std::chrono::steady_clock::now() - started < std::chrono::seconds(20));  // it took hours
  // What is closed is still a value, behind some that are not.
  const std::string some = "a = `${`;\nb = `${f(`${g(1)}`)}`;\n";
  const auto p = analysis::code_parts(*project::language_by_id("javascript"), some);
  REQUIRE(p.values.size() == 1);
  CHECK(some.substr(p.values[0].first, p.values[0].second - p.values[0].first) == "f(`${g(1)}`)");
}

TEST_CASE("lexical: every module of a Python line is an import, renamed ones and those after a semicolon too (ADR 0125)") {
  const auto of = [](const std::string& text) {
    std::string out;
    for (const auto& r : facts("python", text).refs) {
      if (r.kind == "import") out += std::to_string(r.line) + r.target + " ";
    }
    return out;
  };
  CHECK(of("import json as j, yaml as y, os.path\n") == "1json 1yaml 1os.path ");
  CHECK(of("import os; import yaml; from toml import load\n") == "1os 1yaml 1toml ");
  CHECK(of("try: import yaml\nexcept ImportError: yaml = None\n") == "1yaml ");
  CHECK(of("text = 'a; import yaml'\nmap = {1: 'import x'}  # ; import toml\n") == "");
  CHECK(of("\"\"\"How to use it:\nimport yaml\n\"\"\"\nimport os\n") == "4os ");
}

TEST_CASE("lexical: Python classes, methods, privacy, imports, entry") {
  auto f = facts("python", R"(import os, json
from .ring import Ring
from ..util.paths import norm

class Mixer:
    def __init__(self, n):
        self.n = n

    def set_gain(self, track, gain=1.0):
        def clamp(x):
            return x
        return clamp(gain)

    def _private(self):
        pass

def mix(frames, gains):
    return Mixer(len(frames)).set_gain(0, gains[0])

if __name__ == "__main__":
    mix([], [1])
)");
  const auto* m = sym(f, "set_gain");
  REQUIRE(m != nullptr);
  CHECK(m->kind == "method");
  CHECK(m->scope == "Mixer");
  CHECK(m->params == 2);  // self is the object
  CHECK(m->exported);
  CHECK(sym(f, "clamp") == nullptr);  // local to a method
  REQUIRE(sym(f, "_private") != nullptr);
  CHECK_FALSE(sym(f, "_private")->exported);
  REQUIRE(sym(f, "mix") != nullptr);
  CHECK(sym(f, "mix")->kind == "function");
  CHECK(sym(f, "mix")->params == 2);
  CHECK(sym(f, "Mixer")->kind == "class");
  CHECK(sym(f, "main", "") != nullptr);  // the program's entry
  CHECK(has_ref(f, "import", "os"));
  CHECK(has_ref(f, "import", "json"));
  CHECK(has_ref(f, "import", ".ring"));
  CHECK(has_ref(f, "import", "..util.paths"));
  CHECK(has_ref(f, "call", "set_gain"));
  CHECK(has_ref(f, "call", "Mixer"));
  CHECK_FALSE(has_ref(f, "call", "if"));
}

TEST_CASE("lexical: a call keeps what it is made on, a function defined inside another one is no call (bugs.txt 36)") {
  const auto calls = [](std::string_view lang, std::string_view code) {
    std::string out;
    for (const auto& r : analysis::analyze_lexical(*project::language_by_id(lang), code, false, "x").refs) {
      if (r.kind == "call") out += (out.empty() ? "" : " ") + (r.on.empty() ? "" : r.on + ">") + r.target;
    }
    return out;
  };
  CHECK(calls("python", "def cook(o):\n    def jar(o):\n        return self.mix(o)\n    return os.path.join(jar(o), ' '.join(o), o[0].join())\n") ==
        "this>mix os.path>join jar ?>join ?>join");
  CHECK(calls("javascript", "const a = Math.floor(b?.c(1)) + f(...rest(2)) + make().at(3);\nconst o = {\n  draw(ctx) {\n    this.pen.line(ctx);\n  },\n};\n") ==
        "Math>floor b>c f rest make ?>at this.pen>line");
  CHECK(calls("php", "<?php\n$x = 'a'.trim($y).$this->z(1).Shop::open(2).$cart->add(3);\n") == "trim this>z Shop>open $cart>add");
  CHECK(calls("lua", "local t = ring:push(1)\nring.pop(2)\n") == "ring>push ring>pop");
}

TEST_CASE("lexical: JSDoc typedefs are the types of a script (ADR 0086)") {
  auto js = facts("javascript", R"(/**
 * @typedef {Object} Picture a pig
 * @property {string} id
 */
/** @typedef {{id: string, parts: {n: number}}} Breed */
/**
 * @typedef {{
 *   id: string
 * }}
 * Fact
 */
/** @callback Done */
const text = "@typedef {Object} Never";
/** @typedef */
)");
  for (const char* n : {"Picture", "Breed", "Fact", "Done"}) {
    REQUIRE_MESSAGE(sym(js, n) != nullptr, n);
    CHECK(sym(js, n)->kind == "alias");
    CHECK(sym(js, n)->exported);
  }
  CHECK(sym(js, "Picture")->line == 2);
  CHECK(sym(js, "Never") == nullptr);
}

TEST_CASE("lexical: JavaScript and TypeScript exports") {
  auto js = facts("javascript", R"(const fs = require('fs');
import { ring } from './ring.js';
export function mix(a, b) { return ring(a); }
function helper() {}
export const scale = (x, k) => x * k;
export class Track {
  constructor(n) { this.n = n; }
  gain(v) { return v; }
  #secret() {}
}
module.exports = { helper };
)");
  CHECK(sym(js, "mix")->exported);
  CHECK(sym(js, "mix")->params == 2);
  CHECK(sym(js, "helper")->exported);  // module.exports
  CHECK(sym(js, "scale")->exported);
  CHECK(sym(js, "scale")->params == 2);
  REQUIRE(sym(js, "gain") != nullptr);
  CHECK(sym(js, "gain")->scope == "Track");
  CHECK(sym(js, "gain")->exported);
  CHECK_FALSE(sym(js, "#secret")->exported);
  CHECK(has_ref(js, "import", "fs"));
  CHECK(has_ref(js, "import", "./ring.js"));
  auto ts = facts("typescript", R"(export interface Frame { len: number }
export type Gain = number;
enum Mode { A, B }
export class Bus {
  private level: number = 0;
  public push(f: Frame, g: Map<string, number>): void {}
  private reset(): void {}
}
)");
  CHECK(sym(ts, "Frame")->kind == "class");
  CHECK(sym(ts, "Gain")->kind == "alias");
  CHECK(sym(ts, "Mode")->kind == "enum");
  CHECK_FALSE(sym(ts, "Mode")->exported);
  CHECK(sym(ts, "push")->params == 2);  // the comma inside Map<string, number> is no parameter
  CHECK(sym(ts, "push")->exported);
  CHECK_FALSE(sym(ts, "reset")->exported);
}

TEST_CASE("lexical: a word another language keeps for itself is a name like any other") {
  auto js = facts("javascript", R"(export class Queue {
  done(job) { return this.include(job); }
  include(job, other) { return true; }
  end() { if (this.done(1)) { return 2; } }
  for(x) { return x; }
}
)");
  REQUIRE(sym(js, "done") != nullptr);
  CHECK(sym(js, "done")->exported);
  CHECK(sym(js, "include")->params == 2);
  CHECK(sym(js, "end") != nullptr);
  CHECK(has_ref(js, "call", "done"));
  CHECK(has_ref(js, "call", "include"));
  CHECK_FALSE(has_ref(js, "call", "if"));
  auto py = facts("python", "def select(row):\n    if (row):\n        return repeat(row)\n    raise (ValueError(row))\n");
  CHECK(sym(py, "select")->params == 1);
  CHECK(has_ref(py, "call", "repeat"));
  CHECK_FALSE(has_ref(py, "call", "if"));
  CHECK_FALSE(has_ref(py, "call", "raise"));
  // Where it is a word of the language it stays one.
  auto sh = facts("ruby", "def run(x)\n  unless (x)\n    go(x)\n  end\nend\n");
  CHECK_FALSE(has_ref(sh, "call", "unless"));
}

TEST_CASE("lexical: Go functions, methods, exported names, import blocks") {
  auto f = facts("go", R"(package mix

import (
	"fmt"
	ring "example.com/audio/ring"
)
import "example.com/audio/types"

type (
	Gain float32
	Frame struct{ L, R float32 }
)

type Mixer struct {
	tracks int
}

type Source interface {
	Read(buf []Frame) (int, error)
}

func New(n int) *Mixer { return &Mixer{tracks: n} }

func (m *Mixer) SetGain(track int, g Gain) { fmt.Println(track) }

func (m Mixer) count() int { return m.tracks }
)");
  CHECK(sym(f, "New")->exported);
  CHECK(sym(f, "SetGain")->kind == "method");
  CHECK(sym(f, "SetGain")->scope == "Mixer");
  CHECK(sym(f, "SetGain")->params == 2);
  CHECK_FALSE(sym(f, "count")->exported);
  CHECK(sym(f, "Frame")->kind == "struct");
  CHECK(sym(f, "Gain")->kind == "alias");
  REQUIRE(sym(f, "Read") != nullptr);
  CHECK(sym(f, "Read")->scope == "Source");
  CHECK(has_ref(f, "import", "fmt"));
  CHECK(has_ref(f, "import", "example.com/audio/ring"));
  CHECK(has_ref(f, "import", "example.com/audio/types"));
  CHECK(has_ref(f, "call", "Println"));
}

TEST_CASE("lexical: Rust pub items, impl blocks, trait impls, use and mod") {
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

fn main() { let m = Mixer::new(2); }
)");
  CHECK(sym(f, "new")->scope == "Mixer");
  CHECK(sym(f, "new")->exported);
  CHECK(sym(f, "set_gain")->params == 2);
  CHECK_FALSE(sym(f, "clamp")->exported);
  CHECK(sym(f, "fmt")->exported);  // a trait's method
  CHECK(sym(f, "read")->exported);
  CHECK(sym(f, "read")->params == 1);
  CHECK(sym(f, "Source")->kind == "class");
  CHECK(sym(f, "main", "") != nullptr);
  CHECK(has_ref(f, "import", "crate::dsp::chain::Chain"));
  CHECK(has_ref(f, "import", "mod ring"));
}

TEST_CASE("lexical: Java, C# (braces on the next line) and Kotlin") {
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
)");
  CHECK(sym(j, "setGain")->scope == "Mixer");
  CHECK(sym(j, "setGain")->exported);
  CHECK(sym(j, "setGain")->params == 2);
  CHECK_FALSE(sym(j, "clamp")->exported);
  CHECK(sym(j, "main", "") != nullptr);
  CHECK(has_ref(j, "import", "audio.ring.Ring"));
  auto cs = facts("csharp", R"(namespace Audio.Mix
{
    public class Mixer
    {
        public void SetGain(int track, float gain)
        {
        }

        private int Clamp(int x)
        {
            return x;
        }
    }
}
)");
  REQUIRE(sym(cs, "SetGain") != nullptr);
  CHECK(sym(cs, "SetGain")->scope == "Mixer");
  CHECK(sym(cs, "SetGain")->exported);
  CHECK_FALSE(sym(cs, "Clamp")->exported);
  auto kt = facts("kotlin", R"(class Mixer(val n: Int) {
    fun count() = n
    fun setGain(track: Int, gain: Float) { }
    private fun clamp(x: Int): Int = x
}
fun main() { Mixer(2).setGain(0, 1f) }
)");
  REQUIRE(sym(kt, "setGain") != nullptr);
  CHECK(sym(kt, "setGain")->scope == "Mixer");  // an expression body before it opens no scope
  CHECK_FALSE(sym(kt, "clamp")->exported);
  CHECK(sym(kt, "main", "") != nullptr);
}

TEST_CASE("lexical: shell functions, subcommands, sourced files, called commands") {
  auto f = facts("bash", R"(#!/bin/bash
# profile-switch.sh goto|altab|move-win
source ~/.config/hypr/MyScripts/config.sh
. "$DIR/lib.sh"

_dispatch() {
    hyprctl dispatch "$1"
}

notify_profile() {
    notify-send "P$1"
}

ACTION=$1
case "$ACTION" in
    goto)
        save_profile "$BASE" 3 && _dispatch "x"
        ;;
    altab|tab)
        case "$2" in
            inner) echo no ;;
        esac
        ;;
    move-win) ;;
    *) echo "usage" >&2 ;;
esac
)");
  REQUIRE(sym(f, "notify_profile") != nullptr);
  CHECK(sym(f, "notify_profile")->exported);
  CHECK(sym(f, "notify_profile")->params == -1);
  CHECK_FALSE(sym(f, "_dispatch")->exported);
  for (const char* c : {"goto", "altab", "tab", "move-win"}) {
    INFO(c);
    REQUIRE(sym(f, c) != nullptr);
    CHECK(sym(f, c)->kind == "command");
    CHECK(sym(f, c)->exported);
  }
  CHECK(sym(f, "inner") == nullptr);  // a nested case is no subcommand
  CHECK(has_ref(f, "import", "~/.config/hypr/MyScripts/config.sh"));
  CHECK(has_ref(f, "import", "$DIR/lib.sh"));
  CHECK(has_ref(f, "call", "save_profile"));
  CHECK(has_ref(f, "call", "_dispatch"));
  CHECK(has_ref(f, "call", "hyprctl"));
  CHECK_FALSE(has_ref(f, "call", "echo"));
  auto arith = facts("bash", "if (( before > 3 )); then\n  brightnessctl set 40%\nfi\n");
  CHECK_FALSE(has_ref(arith, "call", "before"));  // a variable of (( )), not a command
  CHECK(has_ref(arith, "call", "brightnessctl"));
}

TEST_CASE("lexical: an executable script without subcommands is one command named after its file") {
  const auto* sh = project::language_by_id("bash");
  auto f = analysis::analyze_lexical(*sh, "#!/bin/bash\nhide_all() { :; }\nhide_all\n", false, "MyScripts/show-desktop.sh");
  REQUIRE(sym(f, "show-desktop") != nullptr);
  CHECK(sym(f, "show-desktop")->kind == "command");
  auto lib = analysis::analyze_lexical(*sh, "# sourced by the others\nlog() { :; }\n", false, "lib/common.sh");
  CHECK(sym(lib, "common") == nullptr);  // no #!: a library, not a command
}

TEST_CASE("lexical: Lua, Ruby, PHP") {
  auto lua = facts("lua", R"(local util = require("hypr.util")
local M = {}
function M.bind(key, action) return util.wrap(action) end
local function helper(x) return x end
function M:reload() end
hl.bind("SUPER + T", hl.dsp.exec_cmd("kitty"))
return M
)");
  CHECK(sym(lua, "bind")->scope == "M");
  CHECK(sym(lua, "bind")->params == 2);
  CHECK(sym(lua, "bind")->exported);
  CHECK_FALSE(sym(lua, "helper")->exported);
  CHECK(sym(lua, "reload")->scope == "M");
  CHECK(has_ref(lua, "import", "hypr.util"));
  CHECK(has_ref(lua, "call", "exec_cmd"));
  auto rb = facts("ruby", R"(require_relative 'ring'
class Mixer
  def set_gain(track, gain)
  end

  private

  def clamp(x)
  end
end
)");
  CHECK(sym(rb, "set_gain")->scope == "Mixer");
  CHECK(sym(rb, "set_gain")->exported);
  CHECK_FALSE(sym(rb, "clamp")->exported);
  auto php = facts("php", R"(<?php
require_once __DIR__ . '/ring.php';
class Mixer {
    public function setGain($track, $gain) {}
    private function clamp($x) { return $x; }
}
)");
  CHECK(sym(php, "setGain")->exported);
  CHECK(sym(php, "setGain")->params == 2);
  CHECK_FALSE(sym(php, "clamp")->exported);
  CHECK(has_ref(php, "import", "/ring.php"));
}

TEST_CASE("lexical: imports resolve to project files by the rules of each language") {
  const std::vector<std::string> files = {"app/audio/mix.py",         "app/audio/ring.py",     "app/util/__init__.py",
                                          "web/src/ring.ts",          "web/src/ui/index.tsx",  "pkg/ring/ring.go",
                                          "pkg/ring/buffer.go",       "src/dsp/chain.rs",      "src/ring/mod.rs",
                                          "src/main.rs",              "MyScripts/config.sh",   "lua/hypr/util.lua",
                                          "src/main/java/audio/ring/Ring.java"};
  CHECK(resolve("python", "app/audio/mix.py", ".ring", files) == std::vector<std::string>{"app/audio/ring.py"});
  CHECK(resolve("python", "app/audio/mix.py", "..util", files) == std::vector<std::string>{"app/util/__init__.py"});
  CHECK(resolve("python", "tools/x.py", "audio.ring", files) == std::vector<std::string>{"app/audio/ring.py"});
  CHECK(resolve("python", "tools/x.py", "os", files).empty());
  CHECK(resolve("typescript", "web/src/app.ts", "./ring", files) == std::vector<std::string>{"web/src/ring.ts"});
  CHECK(resolve("typescript", "web/src/app.ts", "./ui", files) == std::vector<std::string>{"web/src/ui/index.tsx"});
  CHECK(resolve("typescript", "web/src/app.ts", "react", files).empty());
  CHECK(resolve("go", "cmd/main.go", "example.com/audio/pkg/ring", files).size() == 2);
  CHECK(resolve("go", "cmd/main.go", "fmt", files).empty());
  CHECK(resolve("rust", "src/main.rs", "crate::dsp::chain::Chain", files) == std::vector<std::string>{"src/dsp/chain.rs"});
  CHECK(resolve("rust", "src/main.rs", "mod ring", files) == std::vector<std::string>{"src/ring/mod.rs"});
  CHECK(resolve("rust", "src/main.rs", "serde::Serialize", files).empty());
  CHECK(resolve("bash", "MyScripts/ws.sh", "~/.config/hypr/MyScripts/config.sh", files) == std::vector<std::string>{"MyScripts/config.sh"});
  CHECK(resolve("bash", "MyScripts/ws.sh", "config.sh", files) == std::vector<std::string>{"MyScripts/config.sh"});
  CHECK(resolve("lua", "init.lua", "hypr.util", files) == std::vector<std::string>{"lua/hypr/util.lua"});
  CHECK(resolve("java", "src/main/java/audio/mix/Mixer.java", "audio.ring.Ring", files) ==
        std::vector<std::string>{"src/main/java/audio/ring/Ring.java"});
}
