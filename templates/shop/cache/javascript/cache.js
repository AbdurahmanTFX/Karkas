// Keeps what was computed for a while: at most `limit` entries, each for `ttl` seconds.
const steadySeconds = () => performance.now() / 1000;

export class Cache {
  // ttl 0: an entry lives until it is pushed out.
  constructor(limit, ttl = 0, clock = steadySeconds) {
    this.limit = limit;
    this.ttl = ttl;
    this.clock = clock;
    this.entries = new Map(); // key -> [value, when it is over]; what was used last stands last
  }

  // The value, undefined when there is none.
  get(key) {
    const entry = this.entries.get(key);
    if (!entry) return undefined;
    this.entries.delete(key);
    if (this.over(entry)) return undefined;
    this.entries.set(key, entry);
    return entry[0];
  }

  put(key, value) {
    this.remove(key);
    if (this.limit <= 0) return;
    if (this.entries.size >= this.limit) this.dropExpired();
    if (this.entries.size >= this.limit) this.remove(this.entries.keys().next().value);
    this.entries.set(key, [value, this.clock() + this.ttl]);
  }

  // False: it was not there.
  remove(key) {
    return this.entries.delete(key);
  }

  // Of those whose time is not over.
  size() {
    this.dropExpired();
    return this.entries.size;
  }

  over(entry) {
    return this.ttl > 0 && this.clock() >= entry[1];
  }

  dropExpired() {
    for (const [key, entry] of this.entries) {
      if (this.over(entry)) this.entries.delete(key);
    }
  }
}
