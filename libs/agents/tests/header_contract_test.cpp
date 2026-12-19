// Agents inside imported blocks (ADR 0027): the public part of a header as the contract, the
// sandbox over the files of a card, the tools of a worker there.
#include <doctest/doctest.h>

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

#include "kk/agents/changes.hpp"
#include "kk/agents/engine.hpp"
#include "kk/agents/header_contract.hpp"
#include "kk/agents/leaf_tools.hpp"
#include "kk/agents/sandbox.hpp"
#include "kk/core/text.hpp"
#include "kk/core/validate.hpp"
#include "kk/test/support.hpp"
#include "scripted.hpp"

using namespace kk;
using json = nlohmann::json;

TEST_CASE("imported blocks: a file of a language without headers keeps its public names (ADR 0051)") {
  using kk::agents::contract_kept;
  const std::string py = "def push(frame):\n    return _wrap(frame)\n\n\ndef _wrap(frame):\n    return frame\n";
  std::string why;
  // Bodies and private names are free.
  CHECK(contract_kept("app/ring.py", py, "def push(frame):\n    return frame\n", &why));
  // A public function gone, a changed parameter count or a new public function is a card change.
  CHECK_FALSE(contract_kept("app/ring.py", py, "def _wrap(frame):\n    return frame\n", &why));
  CHECK(kk::core::contains(why, "push"));
  CHECK_FALSE(contract_kept("app/ring.py", py, "def push(frame, n):\n    return frame\n", &why));
  CHECK_FALSE(contract_kept("app/ring.py", py, py + "\ndef reset():\n    pass\n", &why));
  CHECK(kk::core::contains(why, "new public"));
  // A shell script's subcommands are its contract; data files have none.
  const std::string sh = "#!/bin/bash\ncase \"$1\" in\n  start) echo s ;;\n  stop) echo t ;;\nesac\n";
  CHECK(contract_kept("run.sh", sh, core::replace_all(sh, "echo s", "echo started"), &why));
  CHECK_FALSE(contract_kept("run.sh", sh, core::replace_all(sh, "  stop) echo t ;;\n", ""), &why));
  CHECK(contract_kept("conf/idle.conf", "a = 1\n", "b = 2\n", &why));
}
