#pragma once
// Remarks and requests (docs/adr/0064): messages between people about blocks. A remark is a note on a block
// (and maybe a file and line) for whoever owns it; a request asks the owner of another block for something.
// Neither reaches the AI: a remark can become a pin or a ticket, an accepted request becomes a ticket or a
// change. One record per file: .karkas/remarks/R-NNNN.ksl, .karkas/requests/Q-NNNN.ksl (versioned with the
// project; the thread only grows).
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kk/base/error.hpp"
#include "kk/project/schema.hpp"

namespace kk::project {

struct ThreadLine {
  std::string date;  // YYYY-MM-DD
  std::string who;
  std::string text;
};

struct Remark {
  std::string id;  // R-NNNN
  std::string block;
  std::string at;  // "file:line" or ""
  std::string by = "me";
  std::string created;          // YYYY-MM-DD
  std::string status = "open";  // open | resolved | dismissed
  std::string text;
  std::vector<ThreadLine> thread;
};

struct BlockRequest {
  std::string id;        // Q-NNNN
  std::string from, to;  // blocks ("root" = the project)
  std::string by = "me";
  std::string created;
  std::string kind = "behaviour";  // behaviour | contract | question
  std::string status = "pending";  // pending | accepted | rejected | done
  std::string text;
  std::vector<std::string> sketch;  // KSL diff lines of the wanted interface (contract)
  std::vector<ThreadLine> thread;
  std::string ticket, change;  // what accepting it made
};

std::filesystem::path remarks_dir(const std::filesystem::path& root);
std::filesystem::path requests_dir(const std::filesystem::path& root);

Result<Remark> parse_remark(std::string_view text, std::string_view file);
std::string write_remark(const Remark& r);
Result<BlockRequest> parse_request(std::string_view text, std::string_view file);
std::string write_request(const BlockRequest& q);

// Every remark / request, by id. A file that does not parse is an error naming it.
Result<std::vector<Remark>> load_remarks(const std::filesystem::path& root);
Result<Remark> load_remark(const std::filesystem::path& root, std::string_view id);
VoidResult save_remark(const std::filesystem::path& root, const Remark& r);
Result<std::vector<BlockRequest>> load_requests(const std::filesystem::path& root);
Result<BlockRequest> load_request(const std::filesystem::path& root, std::string_view id);
VoidResult save_request(const std::filesystem::path& root, const BlockRequest& q);

// A new one: the next free id, today's date, status open / pending. Refused: an empty or multi-line text, an
// unknown kind, a contract request without a sketch.
Result<Remark> add_remark(const std::filesystem::path& root, Remark r);
Result<BlockRequest> add_request(const std::filesystem::path& root, BlockRequest q);

// A line in the thread, and a new status when `status` is not empty.
VoidResult reply_remark(const std::filesystem::path& root, std::string_view id, std::string_view who, std::string_view text,
                        std::string_view status = {});
VoidResult reply_request(const std::filesystem::path& root, std::string_view id, std::string_view who, std::string_view text,
                         std::string_view status = {});

// A remark becomes a pin of its block or a ticket limited to it; the remark is resolved with a line naming it.
// Return the pin ("<block>#P<n>") or the ticket id.
Result<std::string> remark_to_pin(const std::filesystem::path& root, const Schema& schema, std::string_view id, std::string_view who);
Result<std::string> remark_to_ticket(const std::filesystem::path& root, std::string_view id, std::string_view who, bool bug);

// Open remarks on each block and pending requests to each block (the badges of the GUI).
std::map<std::string, int> open_remarks_by_block(const std::vector<Remark>& remarks);
std::map<std::string, int> pending_requests_by_block(const std::vector<BlockRequest>& requests);

// E12: a remark or request file that does not parse; W12: one that names a block the schema does not have.
std::vector<Issue> check_remarks(const std::filesystem::path& root, const Schema& schema);

}  // namespace kk::project
