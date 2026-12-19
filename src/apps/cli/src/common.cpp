#include <iostream>

#include "app.hpp"
#include "kk/analysis/analyzer.hpp"
#include "kk/analysis/code_analyzer.hpp"
#include "kk/analysis/index.hpp"

namespace kk::cli {

analysis::ICodeAnalyzer* analyzer() {
  static const auto a = analysis::code_analyzer();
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
