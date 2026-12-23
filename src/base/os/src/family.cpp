#include "family.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#else
#include <signal.h>

#include <charconv>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <thread>

#include "kk/base/text.hpp"
#endif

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

#ifdef _WIN32

std::optional<unsigned long long> born(HANDLE h) {
  FILETIME made{}, ended{}, kernel{}, user{};
  if (!::GetProcessTimes(h, &made, &ended, &kernel, &user)) return std::nullopt;
  return (static_cast<unsigned long long>(made.dwHighDateTime) << 32) | made.dwLowDateTime;
}

std::map<int, Program> programs() {
  std::map<int, Program> out;
  HANDLE all = ::CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (all == INVALID_HANDLE_VALUE) return out;
  PROCESSENTRY32W e{};
  e.dwSize = sizeof e;
  for (BOOL more = ::Process32FirstW(all, &e); more; more = ::Process32NextW(all, &e)) {
    HANDLE h = ::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
    if (h == nullptr) continue;  // of another user
    if (const auto at = born(h)) out[static_cast<int>(e.th32ProcessID)] = {static_cast<int>(e.th32ParentProcessID), *at};
    ::CloseHandle(h);
  }
  ::CloseHandle(all);
  return out;
}

#else

// By /proc; a system without it says nothing.
std::optional<Program> program(int pid) {
  std::ifstream in("/proc/" + std::to_string(pid) + "/stat");
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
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

#endif

// What they started joins them.
void add_children(std::vector<Relative>& family) {
  const auto all = programs();
  for (std::size_t i = 0; i < family.size(); ++i) {
    const auto parent = family[i];
    for (const auto& [pid, p] : all) {
      // Windows keeps the number of a parent that has ended, and gives it to another program.
      if (p.parent == parent.pid && p.born >= parent.born && std::ranges::find(family, pid, &Relative::pid) == family.end()) family.push_back({pid, p.born});
    }
  }
}

#ifndef _WIN32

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

#endif

}  // namespace

void end_family(int pid, [[maybe_unused]] std::chrono::milliseconds time) {
  const auto all = programs();
  const auto it = all.find(pid);
  if (it == all.end()) return;
  std::vector<Relative> family = {{pid, it->second.born}};
  add_children(family);
#ifdef _WIN32
  for (std::size_t i = 0; i < family.size(); ++i) {
    HANDLE h = ::OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(family[i].pid));
    if (h == nullptr) continue;
    if (born(h) == family[i].born) ::TerminateProcess(h, 137);
    ::CloseHandle(h);
    if (i == 0) add_children(family);
  }
#else
  end({family[0]}, time, family);
  end({family.begin() + 1, family.end()}, std::chrono::seconds(1), family);
#endif
}

}  // namespace kk::base
