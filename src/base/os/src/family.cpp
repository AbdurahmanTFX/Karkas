// Not on Windows: a program runs in a job there, which ends with all it started (docs/adr/0046).
#ifndef _WIN32
#include "family.hpp"

#include <signal.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <istream>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "kk/base/text.hpp"

namespace kk::base {

namespace {

struct Program {
  int parent = 0;
  unsigned long long born = 0;  // as the system counts: another program may get the same number later
};

struct Relative {
  int pid = 0;
  unsigned long long born = 0;
};

// By /proc; a system without it says nothing.
std::optional<Program> program(int pid) {
  std::ifstream in("/proc/" + std::to_string(pid) + "/stat");
  const auto text = text_of_proc(in);
  const auto name_ends = text.rfind(')');  // the name may hold anything
  if (name_ends == std::string::npos) return std::nullopt;
  const auto words = split_ws(text.substr(name_ends + 1));  // from the third field on: state, parent, ... 22: when it was born
  if (words.size() < 20 || words[0] == "Z" || words[0] == "X") return std::nullopt;
  Program p;
  std::from_chars(words[1].data(), words[1].data() + words[1].size(), p.parent);
  std::from_chars(words[19].data(), words[19].data() + words[19].size(), p.born);
  return p;
}

std::map<int, Program> programs() {
  std::map<int, Program> out;
  std::error_code ec;
  for (std::filesystem::directory_iterator it("/proc", ec), end; !ec && it != end; it.increment(ec)) {
    const auto name = it->path().filename().string();
    int pid = 0;
    if (const auto r = std::from_chars(name.data(), name.data() + name.size(), pid); r.ec != std::errc() || r.ptr != name.data() + name.size()) continue;
    if (const auto p = program(pid)) out[pid] = *p;
  }
  return out;
}

bool runs(const Relative& r) {
  const auto p = program(r.pid);
  return p && p->born == r.born;
}

// What they started joins them.
void add_children(std::vector<Relative>& family) {
  const auto all = programs();
  for (std::size_t i = 0; i < family.size(); ++i) {
    const auto parent = family[i];
    for (const auto& [pid, p] : all) {
      // The number of a parent that has ended may be another program's by now.
      if (p.parent == parent.pid && p.born >= parent.born && std::ranges::find(family, pid, &Relative::pid) == family.end()) family.push_back({pid, p.born});
    }
  }
}

// They are asked to end; who does not within the time is made to. What they start meanwhile joins the family.
void end(const std::vector<Relative>& some, std::chrono::milliseconds time, std::vector<Relative>& family) {
  for (const auto& r : some) {
    if (runs(r)) ::kill(r.pid, SIGTERM);
  }
  const auto until = std::chrono::steady_clock::now() + time;
  while (std::ranges::any_of(some, runs) && std::chrono::steady_clock::now() < until) {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    add_children(family);
  }
  for (const auto& r : some) {
    if (runs(r)) ::kill(r.pid, SIGKILL);
  }
}

}  // namespace

std::string text_of_proc(std::istream& in) {
  std::string text(4096, '\0');
  in.read(text.data(), static_cast<std::streamsize>(text.size()));  // says a failure by its state
  text.resize(static_cast<std::size_t>(in.gcount()));
  return text;
}

void end_family(int pid, std::chrono::milliseconds time) {
  const auto all = programs();
  const auto it = all.find(pid);
  if (it == all.end()) return;
  std::vector<Relative> family = {{pid, it->second.born}};
  add_children(family);
  end({family[0]}, time, family);
  end({family.begin() + 1, family.end()}, std::chrono::seconds(1), family);
}

}  // namespace kk::base
#endif
