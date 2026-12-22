#pragma once
// The numbers a trial is judged by (docs/adr/0095). The unit is the task: its runs are one number before anything is compared.
#include <cstdint>
#include <vector>

namespace kk::agents {

double median(std::vector<double> v);  // 0 of nothing

struct TrialInterval {
  double value = 0, low = 0, high = 0;
};
// The mean, and between what `level` (0.95) of the means of 10,000 samples of the tasks lie. The same seed, the same numbers.
TrialInterval mean_interval(const std::vector<double>& values, double level, std::uint64_t seed);
// The same of ratios: their geometric mean.
TrialInterval ratio_interval(const std::vector<double>& ratios, double level, std::uint64_t seed);

// How likely differences lean to one side this much when neither side is better: Wilcoxon's signed ranks, exact, both sides.
// Differences of 0 say nothing and are left out.
double signed_ranks(const std::vector<double>& differences);

}  // namespace kk::agents
