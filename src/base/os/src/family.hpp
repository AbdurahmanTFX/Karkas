#pragma once
#include <chrono>
#include <istream>
#include <string>

namespace kk::base {

// Ends a program that runs, with all it started: ended alone it leaves the others running for nobody. It goes first: a shell
// whose command ends takes the next one, and it has `time` to put its things in order. What cannot be asked for
// (another system without /proc) is left alone.
void end_family(int pid, std::chrono::milliseconds time = std::chrono::seconds(2));

// A file of /proc: empty when its program has ended since it was opened. An iterator over the stream would throw then.
std::string text_of_proc(std::istream& in);

}  // namespace kk::base
