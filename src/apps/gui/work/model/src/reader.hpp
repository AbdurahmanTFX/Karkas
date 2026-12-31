#pragma once
// The project as it is on the disk, read in a thread of its own (docs/adr/0101): what the window shows never waits for it.
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "kk/agents/notes_agent.hpp"
#include "kk/analysis/snapshot.hpp"
#include "kk/build/done.hpp"
#include "kk/gui/worker.hpp"
#include "kk/guarantees/book.hpp"
#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"

namespace kk::gui {

// One reading of the project. It stays as it is while the next one goes on.
struct Reading {
  std::uint64_t asked = 0;                         // the last Reader::read it answers; 0: what was written down when the project was open last
  std::shared_ptr<const analysis::Snapshot> snap;  // null: there is no index that can be read
  std::shared_ptr<const project::Schema> schema;   // null: a card cannot be read
  std::shared_ptr<const Boxes> boxes = std::make_shared<const Boxes>();
  std::vector<analysis::RunRow> runs;
  std::shared_ptr<const TicketOrder> tickets = std::make_shared<const TicketOrder>();
  std::vector<project::Change> changes;
  bool notes = false;  // a notes project (ADR 0038): its texts, what its assistant proposes
  std::shared_ptr<const std::map<std::string, NoteText>> note_texts;
  std::vector<agents::NotesProposal> proposals;
  bool tool = false;                               // the AI of the user works here (docs/adr/0123)
  std::shared_ptr<const build::Work> work = std::make_shared<const build::Work>();  // what it is at
  std::string error;
  double index_ms = 0;
};

class Reader {
 public:
  using BookJob = std::function<void(const Result<std::shared_ptr<const guarantees::Book>>&)>;

  // `news`: latest() has something new; called from the thread of the reader.
  Reader(fs::path root, std::function<void()> news);
  ~Reader();
  Reader(const Reader&) = delete;
  Reader& operator=(const Reader&) = delete;

  struct Latest {
    std::shared_ptr<const Reading> reading;        // null: the first one goes on
    std::shared_ptr<const guarantees::Book> book;  // what the parts of the code promise (docs/adr/0095); null: not read yet, or no words for it
    bool book_comes = false;                       // the first one is being read
    std::string seen_block, seen_text;             // of describe()
  };
  [[nodiscard]] Latest latest() const;

  void read(std::uint64_t asked);           // the project changed; `asked` grows with every call
  void describe(const std::string& block);  // what agents see of a block, again after every reading; "" = of none
  // Runs in the thread of the reader, after the readings asked for before it, with the promises of the code as it is then.
  void with_book(BookJob job);

 private:
  struct Own;  // the index, the analyzer: of the thread alone
  void loop();
  void read_now(Own& own, std::uint64_t asked);
  void describe_now(Own& own, const std::string& block);
  void open_book(Own& own);
  void tell(const std::function<void(Latest&)>& what);

  const fs::path root_;
  const std::function<void()> news_;
  mutable std::mutex mu_;
  std::condition_variable cv_;
  bool stop_ = false;
  std::uint64_t asked_ = 0;
  std::string look_at_;
  bool look_again_ = false;  // the text of `look_at_` is of an earlier reading, or of another block
  std::deque<BookJob> jobs_;
  Latest latest_;
  std::thread thread_;  // the last: it uses the others
};

}  // namespace kk::gui
