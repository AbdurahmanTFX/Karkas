#pragma once
// The files of a whole project for an agent that writes none: the assistant of the chat (docs/adr/0098).
#include <memory>

#include "kk/agents/types.hpp"

namespace kk::project {
struct Schema;
}  // namespace kk::project

namespace kk::agents {

// read_file, list_dir and grep over the project: everything but Karkas's own files, the build folder and hidden paths.
std::unique_ptr<IToolHost> reading_tools(const project::Schema& schema);

}  // namespace kk::agents
