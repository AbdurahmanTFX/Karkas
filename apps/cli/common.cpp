#include <iostream>

#include "app.hpp"
#include "kk/index/index.hpp"
#include "kk/code/analyzer.hpp"

namespace kk::cli {

index::ICodeAnalyzer* analyzer() {
  static const auto a = code::code_analyzer();
  return a.get();
}

std::unique_ptr<index::Index> open_index(const fs::path& root, bool update, bool full) {
  auto idx = index::Index::open(root);
  if (!idx) die(idx.error().str());
  if (update) {
    auto st = (*idx)->update({full, analyzer()});
    if (!st) die(st.error().str());
  }
  return std::move(*idx);
}

}  // namespace kk::cli
