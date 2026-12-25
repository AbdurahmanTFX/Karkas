// Keeps what was computed for a while: at most `limit` entries, each for `ttl` seconds. In a file of SQLite, which comes with Node 22.13 and
// later: the entries are there after a restart, and several processes may share them. Keys and values are what JSON can write.
import { DatabaseSync } from 'node:sqlite';

const wallSeconds = () => Date.now() / 1000;

export class Cache {
  // ttl 0: an entry lives until it is pushed out. `path`: the file; without one the entries end with the program.
  constructor(limit, ttl = 0, clock = wallSeconds, path = ':memory:') {
    this.limit = limit;
    this.ttl = ttl;
    this.clock = clock;
    this.db = new DatabaseSync(path);
    this.db.exec(`PRAGMA busy_timeout = 5000; PRAGMA journal_mode = WAL;
      CREATE TABLE IF NOT EXISTS cache (key TEXT PRIMARY KEY, value TEXT NOT NULL, until REAL, used INTEGER NOT NULL);
      CREATE INDEX IF NOT EXISTS cache_used ON cache (used);
      CREATE INDEX IF NOT EXISTS cache_until ON cache (until);`);
  }

  // The value, undefined when there is none.
  get(key) {
    return this.change(() => {
      const found = this.db.prepare('SELECT value FROM cache WHERE key = ?').get(JSON.stringify(key));
      if (!found) return undefined;
      this.db.prepare('UPDATE cache SET used = (SELECT max(used) + 1 FROM cache) WHERE key = ?').run(JSON.stringify(key));
      return JSON.parse(found.value);
    });
  }

  put(key, value) {
    this.change(() => {
      this.db.prepare('DELETE FROM cache WHERE key = ?').run(JSON.stringify(key));
      if (this.limit <= 0) return;
      const tooMany = this.count() - this.limit + 1; // more than one when the limit was higher in the last run
      if (tooMany > 0) this.db.prepare('DELETE FROM cache WHERE key IN (SELECT key FROM cache ORDER BY used LIMIT ?)').run(tooMany);
      const until = this.ttl > 0 ? this.clock() + this.ttl : null;
      this.db.prepare('INSERT INTO cache SELECT ?, ?, ?, coalesce(max(used), 0) + 1 FROM cache').run(JSON.stringify(key), JSON.stringify(value), until);
    });
  }

  // False: it was not there.
  remove(key) {
    return this.change(() => this.db.prepare('DELETE FROM cache WHERE key = ?').run(JSON.stringify(key)).changes > 0);
  }

  // Of those whose time is not over.
  size() {
    return this.change(() => this.count());
  }

  close() {
    this.db.close();
  }

  // One step for whoever else has the file open; what is over is gone before anything is looked at.
  change(work) {
    this.db.exec('BEGIN IMMEDIATE');
    try {
      this.db.prepare('DELETE FROM cache WHERE until <= ?').run(this.clock());
      const result = work();
      this.db.exec('COMMIT');
      return result;
    } catch (error) {
      this.db.exec('ROLLBACK');
      throw error;
    }
  }

  count() {
    return this.db.prepare('SELECT count(*) AS n FROM cache').get().n;
  }
}
