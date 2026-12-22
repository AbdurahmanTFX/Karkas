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

// The journals are finished, tickets get a note and stay open (ADR 0019).
void on_stop_signal(int sig) {
  if (base::cancel_requested()) {
    std::signal(sig, SIG_DFL);
    std::raise(sig);
    return;
  }
  base::request_cancel();
  const char msg[] = "\n· stopping (again to quit at once)\n";
  (void)!::write(2, msg, sizeof msg - 1);
}

}  // namespace

void stop_gently() {
  std::signal(SIGINT, on_stop_signal);
  std::signal(SIGTERM, on_stop_signal);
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
