#pragma once
// A project in Python, shell and TypeScript.
#include "kk/test/support.hpp"

namespace kk::test {

// A Python package, two shell scripts and a TypeScript tool the project does not name in `lang`.
struct Polyglot : test::TempDir {
  Polyglot() {
    test::write(path() / "project.ksl", "@project poly\nlang    python bash\n");
    test::write(path() / "app" / "mixer.py", R"(""" Mixes tracks with a gain each. """
from .ring import push

class Mixer:
    def set_gain(self, track, gain):
        push(track)
        return gain
)");
    test::write(path() / "app" / "ring.py", R"(# A ring of frames between the reader and the mixer.

def push(frame):
    return _wrap(frame)

def _wrap(frame):
    return frame
)");
    test::write(path() / "scripts" / "run.sh", R"(#!/bin/bash
# Starts or stops the mixer service.
source "$HOME/proj/lib/common.sh"

case "$1" in
    start) log "start" ;;
    stop)  log "stop" ;;
esac
)");
    test::write(path() / "lib" / "common.sh", R"(# Helpers every script sources.
log() {
    echo "$*" >&2
}
)");
    test::write(path() / "app" / "test_mixer.py", "from .mixer import Mixer\n\ndef test_gain():\n    assert Mixer().set_gain(0, 1) == 1\n");
    test::write(path() / "tools" / "gen.ts", "export function gen(): void {}\n");
  }
};

}  // namespace kk::test
