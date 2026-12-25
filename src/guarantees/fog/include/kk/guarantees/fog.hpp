#pragma once
// Where to look when no guarantee answers a request (docs/adr/0095): parts nobody wrote a formula for yet, ranked by the words of
// their code and by how near they are to what was found, and those that are not worth one. No model is asked.
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "kk/guarantees/assembly.hpp"

namespace kk::guarantees {

struct Guess {
  std::size_t part = 0;
  double score = 0;                // of the words (BM25), doubled beside a part that was found; 0 = only near one
  std::vector<std::string> words;  // of the request that its code speaks of, the rarest first
  int steps = -1;                  // to the nearest part that was found, 1 or 2; -1 = farther
};
// The best `most` of the parts without a formula. `found`: the parts a search came upon.
std::vector<Guess> guess(const Assembly& a, std::string_view request, const std::vector<std::size_t>& found = {}, std::size_t most = 3);

// Parts that are probably dead: no code of the project uses them, no test names a function of theirs, and for so many days nobody
// changed their files. None where git knows no past; none of an entry, nor, in a project without an entry, of what a block shows.
std::vector<std::size_t> cold(const Assembly& a, int days = 365);

}  // namespace kk::guarantees
