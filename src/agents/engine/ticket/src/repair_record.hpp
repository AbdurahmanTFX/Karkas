#pragma once
// The repair of a bug on its way to be tried by another agent than its author (docs/adr/0100): the files of its blocks as they were before
// the first agent of the ticket, the tests of the one who tried it, and what came of that. It lies in .karkas/cache until the ticket closes,
// so that a later run of the ticket goes on there.
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "kk/project/model.hpp"
#include "kk/project/schema.hpp"
#include "kk/project/tickets.hpp"

namespace kk::agents {

class RepairRecord {
 public:
  RepairRecord(const std::filesystem::path& root, const std::string& ticket);

  // An agent of this bug may write these blocks from now on: their files as they are. A block that is kept already stays as it was at first.
  void keep(const project::Schema& s, const std::vector<std::string>& blocks);
  [[nodiscard]] bool began() const { return began_; }
  // The agent is done: the blocks it did not change are let go. What a human changes in them later is no repair of an agent.
  void settle(const project::Schema& s);

  struct Change {
    std::string file;  // from the project root
    std::string block;
    std::string diff;  // the lines that went and came; words where the file is no text
    std::string now;   // the hash of the file, "" when it is gone
  };
  // The files of the kept blocks that are not as they were. Tests are no part of a repair.
  [[nodiscard]] std::vector<Change> changes(const project::Schema& s) const;

  // The tests of who tried to break the repair, from the project root: those that are there.
  [[nodiscard]] const std::vector<std::string>& tests() const { return tests_; }
  void add_tests(const std::vector<std::string>& files);
  // The tier of the last session that wrote the repair: who tries it is no weaker.
  [[nodiscard]] const std::string& author() const { return author_; }
  void written_by(const std::string& tier);
  // What came of the looks at the repair, one after another.
  [[nodiscard]] const std::string& looks() const { return looks_; }
  void add_look(const std::string& what);

  // The repair waits to be tried; with these lines the ticket ends when it stands. `said`: the repair in the words of its authors.
  void waits(const std::vector<project::ResultLine>& lines, const std::string& said);
  [[nodiscard]] const std::vector<project::ResultLine>& waiting() const { return waiting_; }
  [[nodiscard]] const std::string& said() const { return said_; }
  // It broke: what the worker of the block is told. An empty text: that is settled.
  void broke(const std::string& block, const std::string& how);
  [[nodiscard]] const std::string& how() const { return how_; }
  [[nodiscard]] const std::string& at() const { return at_; }
  // Nobody could break it as it is now; was that so of the changes there are.
  void stands(const std::vector<Change>& changes);
  [[nodiscard]] bool stood(const std::vector<Change>& changes) const;

  // The ticket is closed.
  void forget();
  // The records of tickets that were closed by hand, or are gone.
  static void drop_closed(const std::filesystem::path& root, const project::TicketStore& tickets);

 private:
  struct Was {
    std::string block;
    std::string hash;
    std::string text;
    bool shown = true;  // false: no text, or too long to be kept
  };
  void save() const;

  std::filesystem::path root_, file_;
  bool began_ = false;
  std::set<std::string> blocks_;
  std::map<std::string, Was> files_;  // by path from the project root
  std::vector<std::string> tests_;
  std::vector<project::ResultLine> waiting_;
  std::string said_, author_, looks_;
  std::string how_, at_;
  std::string stood_;
};

}  // namespace kk::agents
