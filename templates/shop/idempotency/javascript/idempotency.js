// Runs a request once for its key and gives the first answer to those that come again, also while the first still runs.
const steadySeconds = () => performance.now() / 1000;

// The key came with another request before.
export class Conflict extends Error {}

export class Idempotency {
  // An answer is kept for `ttl` seconds.
  constructor(ttl, clock = steadySeconds) {
    this.ttl = ttl;
    this.clock = clock;
    this.kept = new Map(); // key -> { request, answer: a promise, until: when it is forgotten }
  }

  // What call() answers, or answered when the key came first. `request` tells two requests apart (its text or a hash of it).
  // An error of call() goes on and is not remembered.
  async run(key, request, call) {
    this.forget();
    const before = this.kept.get(key);
    if (before) {
      if (before.request !== request) throw new Conflict(key);
      return before.answer;
    }
    const entry = { request, answer: (async () => call())(), until: Infinity };
    this.kept.set(key, entry);
    try {
      await entry.answer;
    } catch (error) {
      this.kept.delete(key);
      throw error;
    }
    entry.until = this.clock() + this.ttl;
    return entry.answer;
  }

  // Answers that are kept.
  size() {
    this.forget();
    return this.kept.size;
  }

  forget() {
    const now = this.clock();
    for (const [key, entry] of this.kept) {
      if (now >= entry.until) this.kept.delete(key);
    }
  }
}
