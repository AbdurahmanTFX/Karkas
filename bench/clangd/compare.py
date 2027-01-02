#!/usr/bin/env python3
"""Compares what Karkas reads of C and C++ files with what clangd says of them: functions, types and calls.

A tool for the work on Karkas itself. It is no part of the program, and no build and no test calls it: clangd may be missing, and its
answer depends on its version and on the machine.

    compare.py --karkas build/dev/src/apps/cli/karkas PROJECT             the C and C++ files of a project that Karkas has read
    compare.py --karkas ... --header /usr/include/boost/container/string.hpp    single headers, in a project made for them
    [--files N] at most N files   [--match TEXT] only paths with it   [--json OUT] every difference   [--show N] lines of each kind

clangd takes its flags from compile_commands.json of the project (--commands says where it lies). What it cannot see is not held against
Karkas: code that this configuration switches off, and macros, whose calls it shows as what they stand for.
"""
import argparse
import collections
import json
import os
import re
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import threading
import urllib.parse

CPP = (".c", ".h", ".cc", ".cpp", ".cxx", ".hpp", ".hh", ".hxx", ".ipp", ".inl")
FUNCTIONS = {"Function", "CXXMethod", "CXXConstructor", "CXXDestructor", "CXXConversion"}
TYPES = {"CXXRecord", "Record", "Enum", "ClassTemplateSpecialization", "ClassTemplatePartialSpecialization"}
ALIASES = {"Typedef", "TypeAlias"}
CALLS = {"Call", "CXXMemberCall"}
BUILDS = {"CXXFunctionalCast", "CXXTemporaryObject", "CXXUnresolvedConstruct", "CXXConstruct"}
CASTS = {"static_cast", "const_cast", "reinterpret_cast", "dynamic_cast"}


class Clangd:
    def __init__(self, root, commands, timeout):
        args = ["clangd", "--log=error", "--background-index=false", "--clang-tidy=false", "-j=2"]
        if commands:
            args.append("--compile-commands-dir=" + commands)
        self.p = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, cwd=root)
        self.timeout, self.n = timeout, 0
        self.errors, self.off = {}, {}
        said = self.ask("initialize", {"processId": None, "rootUri": self.uri(root), "capabilities": {
            "textDocument": {"inactiveRegionsCapabilities": {"inactiveRegions": True},
                             "semanticTokens": {"requests": {"full": True}, "tokenTypes": [], "tokenModifiers": [], "formats": ["relative"]}}}})
        self.legend = said["capabilities"]["semanticTokensProvider"]["legend"]["tokenTypes"]
        self.tell("initialized", {})

    @staticmethod
    def uri(path):
        return "file://" + urllib.parse.quote(path)

    def send(self, message):
        body = json.dumps({"jsonrpc": "2.0", **message}).encode()
        self.p.stdin.write(b"Content-Length: %d\r\n\r\n" % len(body) + body)
        self.p.stdin.flush()

    def tell(self, method, params):
        self.send({"method": method, "params": params})

    def ask(self, method, params):
        self.n += 1
        self.send({"id": self.n, "method": method, "params": params})
        late = threading.Timer(self.timeout, self.p.kill)
        late.start()
        try:
            while True:
                m = self.read()
                if m.get("id") == self.n and "method" not in m:
                    if "error" in m:
                        raise RuntimeError(m["error"].get("message", "clangd failed"))
                    return m["result"]
                if m.get("method") == "textDocument/publishDiagnostics":
                    self.errors[m["params"]["uri"]] = [d["message"].split("\n")[0] for d in m["params"]["diagnostics"] if d.get("severity") == 1]
                elif m.get("method") == "textDocument/inactiveRegions":
                    self.off[m["params"]["textDocument"]["uri"]] = m["params"]["regions"]
        finally:
            late.cancel()

    def read(self):
        size = 0
        while True:
            head = self.p.stdout.readline()
            if not head:
                raise EOFError("clangd ended")
            if not head.strip():
                break
            if head.lower().startswith(b"content-length"):
                size = int(head.split(b":")[1])
        return json.loads(self.p.stdout.read(size))

    def look(self, path, text):
        uri = self.uri(path)
        self.tell("textDocument/didOpen", {"textDocument": {"uri": uri, "languageId": "c" if path.endswith(".c") else "cpp", "version": 1, "text": text}})
        try:
            tree = self.ask("textDocument/ast", {"textDocument": {"uri": uri}})
            tokens = self.ask("textDocument/semanticTokens/full", {"textDocument": {"uri": uri}})
        finally:
            if self.p.poll() is None:
                self.tell("textDocument/didClose", {"textDocument": {"uri": uri}})
        macros, line, at = set(), 0, 0
        lines = text.split("\n")
        data = tokens["data"]
        for i in range(0, len(data), 5):
            line, at = line + data[i], data[i + 1] + (0 if data[i] else at)
            if self.legend[data[i + 3]] == "macro" and line < len(lines):
                macros.add(lines[line][at:at + data[i + 2]])
        off = set()
        for r in self.off.get(uri, []):
            off.update(range(r["start"]["line"] + 1, r["end"]["line"] + 2))
        return tree, macros, off, self.errors.get(uri, [])


def last(name):
    """push of lib::Ring<T>::push"""
    if re.search(r"\boperator\b", name):
        sign = re.sub(r"\s+", "", name[name.index("operator"):])
        return sign if not re.match(r"operator\w", sign) else "operator"  # of a conversion: both write its type in their own way
    return re.sub(r"<.*>", "", name).split("::")[-1].split(".")[-1].strip()


def of_clangd(tree, lines_of):
    """(functions, types, aliases, calls, builds) as (name, first line, last line), (name, line, column of its end, through a variable, the line
    its chain begins in) and the (name, line) of objects that are built. What is defined inside a function is a part of it here as with Karkas."""
    functions, types, aliases, calls, builds = [], [], [], [], set()
    open_ = [(tree, "", False)]
    while open_:
        node, owner, inside = open_.pop()
        kind, name, place = node["kind"], node.get("detail", ""), node.get("range")
        kids = node.get("children", [])
        inner = owner
        if node["role"] == "declaration":
            lines = (place["start"]["line"] + 1, place["end"]["line"] + 1) if place else None
            if kind in TYPES:
                inner = name or owner
                whole = " definition" in node.get("arcana", "") or any(k["kind"] == "EnumConstant" for k in kids)
                if lines and whole and name and "(" not in name and not inside:
                    types.append((last(name), *lines))
            elif kind in ALIASES and lines:
                aliases.append((last(name), *lines))
            elif kind in FUNCTIONS and any(k["kind"] in ("Compound", "CXXTry") for k in kids):
                if lines and not inside:
                    called = last(name)
                    if kind in ("CXXConstructor", "CXXDestructor"):  # clangd gives them no name
                        m = re.search(r"(~\s*\w+|\w+)\s*(?:<[^()]*>\s*)?\(", "\n".join(lines_of[lines[0] - 1:lines[1]])) if not owner else None
                        called = m.group(1).replace(" ", "") if m else ("~" if kind == "CXXDestructor" else "") + last(owner)
                    functions.append((called, *lines))
                inside = True
        elif node["role"] == "expression" and kind in CALLS and kids:
            callee = kids[0]
            while callee["kind"] in ("ImplicitCast", "Paren") and callee.get("children"):
                callee = callee["children"][0]
            # Of a name that depends on a template clangd gives the place alone.
            if callee.get("range") and callee["kind"] in ("DeclRef", "Member", "UnresolvedLookup", "UnresolvedMember", "CXXDependentScopeMember", "DependentScopeDeclRef"):
                end = callee["range"]["end"]
                variable = callee["kind"] == "DeclRef" and re.search(r" (ParmVar|Var) 0x", callee.get("arcana", "")) is not None
                begins = place["start"]["line"] + 1 if place else end["line"] + 1  # Karkas gives a chain over several lines the line it begins in
                calls.append((callee.get("detail", ""), end["line"] + 1, end["character"], variable, begins))
        elif node["role"] == "expression" and kind in BUILDS and place:
            m = re.match(r"(?:\w+::)*(\w+)", lines_of[place["start"]["line"]][place["start"]["character"]:])
            if m:
                builds.add((m.group(1), place["start"]["line"] + 1))
        open_.extend((k, inner, inside) for k in reversed(kids))
    return functions, types, aliases, calls, builds


def name_before(lines, line, at):
    """The name that ends there, without the arguments of a template."""
    text = lines[line - 1][:at] if line <= len(lines) else ""
    if text.endswith(">") and "operator" not in text[-12:]:
        depth = 0
        for i in range(len(text) - 1, -1, -1):
            depth += {">": 1, "<": -1}.get(text[i], 0)
            if depth == 0:
                text = text[:i]
                break
    m = re.search(r"(~?\w+)\s*$", text)
    return m.group(1) if m else ""


def of_karkas(root):
    db = sqlite3.connect(f"file:{os.path.join(root, '.karkas/index.db')}?mode=ro", uri=True)
    out = {}
    for key, text in db.execute("select hash, json from facts"):
        path = re.sub(r"^(?:[0-9a-f]{16}:)?(?:api:)?", "", key.split("@", 1)[1].rsplit("@", 1)[0])  # what the build and the folder say
        out[path] = json.loads(text)
    return out


def compare(facts, tree, macros, off, text):
    lines = text.split("\n")
    functions, types, aliases, calls, builds = of_clangd(tree, lines)
    ours = [(last(d["n"]), d["f"], d["t"], d["k"]) for d in facts["defs"]]
    also = {(last(a), d["f"]) for d in facts["defs"] for a in d.get("a", [])}
    out = collections.defaultdict(list)
    count = collections.Counter()

    def source(line):
        return lines[line - 1].strip()[:140] if 0 < line <= len(lines) else ""

    for what, theirs, kinds in (("function", functions, ("function",)), ("type", types, ("type",))):
        mine = [o for o in ours if o[3] in kinds]
        used = set()
        for name, a, b in theirs:
            count[what] += 1
            hit = next((i for i, o in enumerate(mine) if i not in used and o[0] == name and o[1] <= b and o[2] >= a), None)
            if hit is not None:
                used.add(hit)
                continue
            if (name, a) in also or any(o[0] == name and o[1] <= b and o[2] >= a for o in ours):
                continue
            made = name not in text or not any(re.search(rf"(?<!\w){re.escape(name)}(?!\w)", lines[i]) for i in range(a - 1, min(b, len(lines))))
            out[f"{what} lost" + (", its name is made by a macro" if made else "")].append((a, name, source(a)))
        for i, o in enumerate(mine):
            if i in used or any(o[0] == n and o[1] <= b and o[2] >= a for n, a, b in theirs + aliases):
                continue
            switched = o[1] in off or o[2] in off or any(k in off for k in range(o[1], o[2] + 1))
            out[f"{what} only here" + (", switched off for clangd" if switched else "")].append((o[1], o[0], source(o[1])))

    mine = collections.Counter((last(r["t"]), r["l"]) for r in facts["refs"] if r["k"] == "call")
    theirs = collections.Counter()
    through = set()
    for name, line, at, variable, begins in calls:
        said = name_before(lines, line, at)
        if said and not last(name).startswith("operator"):  # with us a < b is no call
            if (said, line) not in mine and (said, begins) in mine:
                line = begins
            theirs[(said, line)] += 1
            if variable:
                through.add((said, line))
    count["call"] = sum(theirs.values())
    seen = {k for k in mine}
    for (name, line), n in sorted(theirs.items(), key=lambda x: x[0][1]):
        if (name, line) not in seen and not any((name, line + d) in seen for d in (-1, 1)):
            if name in macros:
                continue  # clangd shows what stands behind it
            handed = not re.search(rf"(?<!\w){re.escape(name)}\s*(<.*>\s*)?\)?\s*\(", "\n".join(lines[line - 1:line + 1]))
            out["call lost" + (", it goes through a variable" if (name, line) in through else ", a macro makes it of the name" if handed else "")] += [(line, name, source(line))] * n
    for (name, line), n in sorted(mine.items(), key=lambda x: x[0][1]):
        if (name, line) in theirs or any((name, line + d) in theirs for d in (-1, 1)):
            continue
        why = ", a macro" if name in macros else ", a cast" if name in CASTS else ", switched off for clangd" if line in off else ", it builds an object" if (name, line) in builds else ""
        out["call only here" + why].append((line, name, source(line)))
    return count, out


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("project", nargs="?")
    a.add_argument("--karkas", required=True)
    a.add_argument("--header", action="append", default=[])
    a.add_argument("--commands", help="the folder of compile_commands.json")
    a.add_argument("--files", type=int, default=0)
    a.add_argument("--match", default="")
    a.add_argument("--json")
    a.add_argument("--show", type=int, default=5)
    a.add_argument("--timeout", type=int, default=120, help="seconds clangd may take for one answer")
    o = a.parse_args()
    if shutil.which("clangd") is None:
        sys.exit("clangd is not installed")
    if bool(o.project) == bool(o.header):
        a.error("a project or --header")
    made = None
    root = os.path.realpath(o.project) if o.project else ""
    beside = {}
    if o.header:
        made = root = os.path.realpath(tempfile.mkdtemp(prefix="karkas_clangd_"))
        with open(os.path.join(root, "project.ksl"), "w") as f:
            f.write("@project headers\nlang cpp\n")
        for h in o.header:
            at = re.sub(r"^/(usr/)?(local/)?(include/)?", "", os.path.realpath(h))
            os.makedirs(os.path.dirname(os.path.join(root, at)), exist_ok=True)
            shutil.copyfile(h, os.path.join(root, at))
            beside[at] = os.path.realpath(h)
        subprocess.run([o.karkas, "import", "--box", "--apply"], cwd=root, check=True, stdout=subprocess.DEVNULL)
    try:
        subprocess.run([o.karkas, "check"], cwd=root, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        facts = of_karkas(root)
        if made:  # of a box only what is asked for is read
            paths = list(beside)
        else:
            paths = sorted(p for p in facts if p.endswith(CPP) and o.match in p and os.path.exists(os.path.join(root, p)))
        if o.files and len(paths) > o.files:
            paths = paths[::len(paths) // o.files + 1]
        report(o, root, facts, paths, beside)
    finally:
        if made:
            shutil.rmtree(made, ignore_errors=True)


def report(o, root, facts, paths, beside):
    clangd = Clangd(root, o.commands, o.timeout)
    count, all_, unsure, dead = collections.Counter(), collections.defaultdict(list), {}, []
    for i, p in enumerate(paths):
        at = beside.get(p, os.path.join(root, p))
        with open(at, encoding="utf-8", errors="replace") as f:
            text = f.read()
        if p not in facts:
            dead.append(f"{p}: Karkas has not read it")
            continue
        try:
            tree, macros, off, errors = clangd.look(at, text)
        except (EOFError, OSError, RuntimeError) as e:
            dead.append(f"{p}: {e}")
            clangd = Clangd(root, o.commands, o.timeout)
            continue
        if tree is None:
            dead.append(f"{p}: clangd has no tree of it")
            continue
        if errors:  # what stands behind an error clangd may have left out
            unsure[p] = errors
        n, out = compare(facts[p], tree, macros, off, text)
        count += n
        for kind, found in out.items():
            all_[kind] += [{"file": p, "line": line, "name": name, "source": source, "errors": len(errors)} for line, name, source in found]
        if sys.stderr.isatty():
            print(f"\r{i + 1}/{len(paths)}", end="", file=sys.stderr)
    clangd.p.kill()
    print(f"{len(paths) - len(dead)} files; clangd knows {count['function']} functions, {count['type']} types, {count['call']} calls in them")
    for kind in sorted(all_, key=lambda k: ("lost" not in k, k)):
        found = all_[kind]
        sure = [x for x in found if not x["errors"]]
        print(f"\n{kind}: {len(found)}" + (f" ({len(sure)} in files clangd reads without an error)" if len(sure) != len(found) else ""))
        for x in (sure or found)[:o.show]:
            print(f"  {x['file']}:{x['line']} {x['name']}: {x['source']}")
    if unsure:
        print(f"\nclangd has errors in {len(unsure)} files: " + "; ".join(f"{p}: {e[0]}" for p, e in list(unsure.items())[:3]))
    for d in dead[:5]:
        print("not compared: " + d)
    if o.json:
        with open(o.json, "w") as f:
            json.dump({"count": count, "differences": all_, "errors": unsure, "not compared": dead}, f, indent=1)


if __name__ == "__main__":
    main()
