#include <unistd.h>

#include <csignal>
#include <iostream>

#include "app.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/index.hpp"
#include "kk/base/cancel.hpp"
#include "kk/guarantees/change.hpp"

namespace kk::cli {

namespace {

// The journals are finished, tickets get a note and stay open (ADR 0019). The same signal again ends the program at once; the other one is
// the same stop once more: Ctrl+C reaches a command and the one that runs it, which passes its own stop on (docs/adr/0098).
void on_stop_signal(int sig) {
  static volatile std::sig_atomic_t came[2] = {0, 0};
  auto& again = came[sig == SIGTERM ? 1 : 0];
  if (again != 0) {
    std::signal(sig, SIG_DFL);
    std::raise(sig);
    return;
  }
  again = 1;
  if (base::cancel_requested()) return;
  base::request_cancel();
  const char msg[] = "\n· stopping (again to quit at once)\n";
  (void)!::write(2, msg, sizeof msg - 1);
}

}  // namespace

void stop_gently() {
  std::signal(SIGINT, on_stop_signal);
  std::signal(SIGTERM, on_stop_signal);
#ifdef SIGHUP
  // Its terminal was closed. Who started it with nohup wants it to go on.
  if (const auto was = std::signal(SIGHUP, on_stop_signal); was == SIG_IGN) std::signal(SIGHUP, SIG_IGN);
#endif
}

analysis::ICodeAnalyzer* analyzer() {
  static const auto a = guarantees::code_analyzer();
  return a.get();
}

std::unique_ptr<analysis::Index> open_index(const fs::path& root, bool update, bool full) {
  auto idx = analysis::Index::open(root);
  if (!idx) die(idx.error().str());
  if (update) {
    auto st = (*idx)->update({full, analyzer()});
    if (!st) die(st.error().str());
  }
  return std::move(*idx);
}

}  // namespace kk::cli
