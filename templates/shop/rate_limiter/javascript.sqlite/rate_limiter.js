// Lets so many requests a second pass for each key (a token bucket) and says how long the others wait. In a file of SQLite, which comes with
// Node 22.13 and later: several processes keep to one rate together, and a restart gives nobody a new share.
import { DatabaseSync } from 'node:sqlite';

const wallSeconds = () => Date.now() / 1000;
const ROUNDING = 1e-9;

export class RateLimiter {
  // `rate` requests a second, `burst` at once after a rest. `path`: the file; without one the limiter is for this program alone.
  constructor(rate, burst, clock = wallSeconds, path = ':memory:') {
    if (!(rate > 0 && burst >= 1 - ROUNDING && burst < Infinity)) throw new RangeError(`rate is more than 0 and burst at least 1, not ${rate} and ${burst}`); // nobody would ever pass
    this.rate = rate;
    this.burst = burst;
    this.clock = clock;
    this.db = new DatabaseSync(path);
    // left: requests that may pass now; at: when that was counted; full: when there are `burst` of them again
    this.db.exec(`PRAGMA busy_timeout = 5000; PRAGMA journal_mode = WAL;
      CREATE TABLE IF NOT EXISTS buckets (key TEXT PRIMARY KEY, left REAL NOT NULL, at REAL NOT NULL, full REAL NOT NULL);
      CREATE INDEX IF NOT EXISTS buckets_full ON buckets (full);`);
  }

  // 0: go on; else the seconds to wait, and nothing was taken.
  take(key) {
    const now = this.clock();
    return this.change(() => {
      this.db.prepare('DELETE FROM buckets WHERE full <= ?').run(now); // a key that has rested is like one that never came
      const before = this.db.prepare('SELECT left, at FROM buckets WHERE key = ?').get(key) ?? { left: this.burst, at: now };
      const more = before.left + Math.max(0, now - before.at) * this.rate;
      const left = more < this.burst ? more : this.burst; // no time at a rate without an end is no number
      const passes = left >= 1 - ROUNDING;
      const after = passes ? left - 1 : left;
      this.db.prepare('INSERT OR REPLACE INTO buckets VALUES (?, ?, ?, ?)').run(key, after, now, now + (this.burst - after) / this.rate);
      return passes ? 0 : (1 - left) / this.rate;
    });
  }

  // Keys that are known at the moment.
  size() {
    return this.db.prepare('SELECT count(*) AS n FROM buckets').get().n;
  }

  close() {
    this.db.close();
  }

  // One step for whoever else has the file open.
  change(work) {
    this.db.exec('BEGIN IMMEDIATE');
    try {
      const result = work();
      this.db.exec('COMMIT');
      return result;
    } catch (error) {
      this.db.exec('ROLLBACK');
      throw error;
    }
  }
}
