#pragma once

namespace kk::runner {

// Ends a program that runs, with all it started: ended alone it leaves the others running for nobody. It goes first: a shell
// whose command ends takes the next one. What cannot be asked for (another system without /proc) is left alone.
void end_family(int pid);

}  // namespace kk::runner
