// A payment comes twice, then its key comes with another sum.
#include <cstdio>
#include <optional>
#include <string>

#include "idempotency.hpp"

struct Receipt {
  int number;
  int sum;
};

int main() {
  double now = 0;
  int paid = 0;
  idempotency::Idempotency<Receipt> once(3600, [&now] { return now; });
  const auto pay = [&](const std::string& key, int sum) {
    const auto r = once.run(key, "pay " + std::to_string(sum), [&] { return std::optional(Receipt{++paid, sum}); });
    if (r.how == idempotency::How::conflict) std::printf("%s: refused, this key was another payment\n", key.c_str());
    else std::printf("%s: receipt %d for %d%s\n", key.c_str(), r.answer->number, r.answer->sum, r.how == idempotency::How::again ? " (again)" : "");
  };
  pay("k1", 5);
  pay("k1", 5);
  pay("k1", 500);
  pay("k2", 7);
  std::printf("paid %d times, answers kept: %zu\n", paid, once.size());
  now = 3600;
  std::printf("an hour later answers kept: %zu\n", once.size());
}
