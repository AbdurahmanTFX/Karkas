#include "kk/agents/trial_figures.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

namespace kk::agents {

namespace {

constexpr int kSamples = 10'000;

double mean(const std::vector<double>& v) {
  double sum = 0;
  for (const auto x : v) sum += x;
  return v.empty() ? 0 : sum / static_cast<double>(v.size());
}

}  // namespace

double median(std::vector<double> v) {
  if (v.empty()) return 0;
  std::ranges::sort(v);
  return v.size() % 2 == 1 ? v[v.size() / 2] : (v[v.size() / 2 - 1] + v[v.size() / 2]) / 2;
}

TrialInterval mean_interval(const std::vector<double>& values, double level, std::uint64_t seed) {
  TrialInterval out;
  if (values.empty()) return out;
  out.value = mean(values);
  std::mt19937_64 rng(seed);
  std::vector<double> means(kSamples);
  for (auto& m : means) {
    double sum = 0;
    for (std::size_t i = 0; i < values.size(); ++i) sum += values[rng() % values.size()];
    m = sum / static_cast<double>(values.size());
  }
  std::ranges::sort(means);
  const auto at = [&](double share) { return means[static_cast<std::size_t>(std::clamp(share * kSamples, 0.0, kSamples - 1.0))]; };
  out.low = at((1 - level) / 2);
  out.high = at(1 - (1 - level) / 2);
  return out;
}

TrialInterval ratio_interval(const std::vector<double>& ratios, double level, std::uint64_t seed) {
  std::vector<double> logs;
  for (const auto r : ratios) {
    if (r > 0) logs.push_back(std::log(r));
  }
  if (logs.empty()) return {};
  const auto l = mean_interval(logs, level, seed);
  return {std::exp(l.value), std::exp(l.low), std::exp(l.high)};
}

double signed_ranks(const std::vector<double>& differences) {
  std::vector<double> d;
  std::ranges::copy_if(differences, std::back_inserter(d), [](double x) { return x != 0; });
  if (d.empty()) return 1;
  std::ranges::sort(d, {}, [](double x) { return std::abs(x); });
  // Twice the rank: the mean rank of equal ones is a whole number then.
  std::vector<std::size_t> rank(d.size());
  for (std::size_t i = 0; i < d.size();) {
    std::size_t j = i;
    while (j < d.size() && std::abs(d[j]) == std::abs(d[i])) ++j;
    for (std::size_t k = i; k < j; ++k) rank[k] = i + j + 1;
    i = j;
  }
  std::size_t all = 0, plus = 0;
  for (std::size_t i = 0; i < d.size(); ++i) {
    all += rank[i];
    plus += d[i] > 0 ? rank[i] : 0;
  }
  // How likely each sum is when every sign is a coin.
  std::vector<double> p(all + 1, 0.0);
  p[0] = 1;
  for (const auto r : rank) {
    for (std::size_t s = all + 1; s-- > 0;) p[s] = 0.5 * p[s] + (s >= r ? 0.5 * p[s - r] : 0.0);
  }
  const auto far = std::max(plus, all - plus);
  double tail = 0;
  for (std::size_t s = far; s <= all; ++s) tail += p[s];
  return std::min(1.0, 2 * tail);
}

}  // namespace kk::agents
