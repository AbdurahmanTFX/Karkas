#pragma once
// What leaves the project (docs/adr/0115): the project or a block of it as a zip, and which of its blocks the library takes.
#include <atomic>
#include <cstddef>
#include <future>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kk/edit/export.hpp"

namespace kk::gui {

class State;

class ExportDialog {
 public:
  explicit ExportDialog(State& s) : s_(s) {}
  ~ExportDialog() { stop_ = true; }  // and waits for the threads: their futures do
  ExportDialog(const ExportDialog&) = delete;
  ExportDialog& operator=(const ExportDialog&) = delete;

  void open_zip(std::string block);      // "" = the project
  void open_sending(const std::string& block);  // the blocks in it, "" = in the project
  void draw();
  [[nodiscard]] bool busy() const { return counts_.valid() || writes_.valid(); }  // it needs frames

 private:
  void count();
  void save();
  void poll();
  void draw_zip();
  void draw_choice();
  void draw_done();
  void draw_sending();
  void leave();

  State& s_;
  enum class Shown { Nothing, Zip, Sending } shown_ = Shown::Nothing;
  std::string block_;
  bool everything_ = false;
  std::string file_;
  bool named_ = false;  // by the person: another choice of files leaves the name alone
  std::string error_;
  std::optional<edit::Outgoing> what_;
  std::optional<base::Zipped> done_;
  std::vector<std::pair<std::string, std::string>> blocks_;  // of the second page: a block, why the library does not take it
  std::atomic<std::size_t> packed_ = 0;
  std::atomic<bool> stop_ = false;
  // The last ones: they end before anything they use is gone.
  std::future<Result<edit::Outgoing>> counts_;
  std::future<Result<base::Zipped>> writes_;
};

}  // namespace kk::gui
