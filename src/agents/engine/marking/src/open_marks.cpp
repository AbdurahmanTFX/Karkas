#include "open_marks.hpp"

#include <expected>
#include <memory>
#include <mutex>

#include "kk/agents/desk.hpp"
#include "kk/base/error.hpp"
#include "kk/edit/marks.hpp"
#include "kk/guarantees/book.hpp"

namespace kk::agents {

Result<std::unique_ptr<edit::Marks>> open_marks(Desk& desk, edit::Marks::Disk disk) {
  std::lock_guard lk(desk.mu);
  desk.reindex();
  const auto book = guarantees::Book::open(*desk.idx, desk.analyzer);
  if (!book) return std::unexpected(book.error());
  auto marks = std::make_unique<edit::Marks>((*book)->schema(), (*book)->graph(), disk);
  if (auto r = marks->carry_renames(); !r) return std::unexpected(r.error());
  return marks;
}

}  // namespace kk::agents
