// Lets so many requests a second pass for each key (a token bucket) and says how long the others wait.
const steadySeconds = () => performance.now() / 1000;
const ROUNDING = 1e-9;

export class RateLimiter {
  // `rate` requests a second, `burst` at once after a rest.
  constructor(rate, burst, clock = steadySeconds) {
    if (!(rate > 0 && burst >= 1 - ROUNDING)) throw new RangeError(`rate is more than 0 and burst at least 1, not ${rate} and ${burst}`); // nobody would ever pass
    this.rate = rate;
    this.burst = burst;
    this.clock = clock;
    this.buckets = new Map(); // key -> { left: requests that may pass now, at: when that was counted }
    this.sweepAt = clock() + burst / rate;
  }

  // 0: go on; else the seconds to wait, and nothing was taken.
  take(key) {
    const now = this.clock();
    if (now >= this.sweepAt) {
      for (const [k, b] of this.buckets) {
        if (this.leftOf(b, now) >= this.burst) this.buckets.delete(k); // like one that never came
      }
      this.sweepAt = now + this.burst / this.rate;
    }
    const left = this.leftOf(this.buckets.get(key) ?? { left: this.burst, at: now }, now);
    const passes = left >= 1 - ROUNDING;
    this.buckets.set(key, { left: passes ? left - 1 : left, at: now });
    return passes ? 0 : (1 - left) / this.rate;
  }

  // Keys that are known at the moment.
  size() {
    return this.buckets.size;
  }

  leftOf(bucket, now) {
    const left = bucket.left + (now - bucket.at) * this.rate;
    return left < this.burst ? left : this.burst; // no time at a rate without an end is no number
  }
}
