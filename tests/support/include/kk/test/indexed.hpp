#pragma once
// A project with its index, for the tests of what is read from it.
#include <doctest/doctest.h>

#include <filesystem>
#include <memory>
#include <utility>

#include "kk/analysis/index.hpp"

namespace kk::test {

namespace fs = std::filesystem;

inline std::unique_ptr<analysis::Index> open_index(const fs::path& root) {
  auto idx = analysis::Index::open(root);
  REQUIRE_MESSAGE(idx, (idx ? "" : idx.error().str()));
  return std::move(*idx);
}

inline analysis::UpdateStats update(analysis::Index& idx, bool full = false) {
  auto r = idx.update({full, nullptr});
  REQUIRE_MESSAGE(r, (r ? "" : r.error().str()));
  return *r;
}

}  // namespace kk::test
