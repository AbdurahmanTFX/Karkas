#pragma once
// Accepting requests between blocks (docs/adr/0064). A request reaches the AI only as what accepting it
// makes: a ticket for its block, or a change proposal of the block's contract.
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "kk/core/error.hpp"
#include "kk/core/remarks.hpp"

namespace kk::agents {

// behaviour: a feature ticket limited to the `to` block, with a fact naming the request; contract: a pending
// change C-NNNN of the `to` block made from the sketch; question: refused (answer it in the thread). The
// request becomes accepted, names what it made, and its thread says who accepted it.
kk::Result<core::BlockRequest> accept_request(const std::filesystem::path& root, std::string_view id, std::string_view who);

// Accepted requests become done once their ticket is closed and their change approved; returns their ids.
std::vector<std::string> finish_requests(const std::filesystem::path& root);

}  // namespace kk::agents
