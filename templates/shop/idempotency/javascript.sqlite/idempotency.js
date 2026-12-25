// Runs a request once for its key and gives the first answer to those that come again, also while the first still runs. In a file of
// SQLite, which comes with Node 22.13 and later: also after a restart, and also when they come to another process. An answer is what JSON
// can write.
import { DatabaseSync } from 'node:sqlite';

const wallSeconds = () => Date.now() / 1000;

// The key came with another request before.
export class Conflict extends Error {}

// The first request with this key has no answer yet: another process works on it, or ended while it did. Nobody knows then whether it was
// done, so the key is refused until its time is over.
export class Running extends Conflict {}

export class Idempotency {
  // An answer is kept for `ttl` seconds. `path`: the file; without one the answers end with the program.
  constructor(ttl, clock = wallSeconds, path = ':memory:') {
    this.ttl = ttl;
    this.clock = clock;
    this.here = new Map(); // key -> the answer this process works on, a promise
    this.db = new DatabaseSync(path);
    this.db.exec(`PRAGMA busy_timeout = 5000; PRAGMA journal_mode = WAL;
      CREATE TABLE IF NOT EXISTS answers (key TEXT PRIMARY KEY, request TEXT NOT NULL, answer TEXT, until REAL NOT NULL);
      CREATE INDEX IF NOT EXISTS answers_until ON answers (until);`);
  }

  // What call() answers, or answered when the key came first. `request` tells two requests apart (its text or a hash of it).
  // An error of call() goes on and is not remembered.
  async run(key, request, call) {
    const kept = this.change(() => {
      const found = this.db.prepare('SELECT request, answer FROM answers WHERE key = ?').get(key);
      if (!found) this.db.prepare('INSERT INTO answers VALUES (?, ?, NULL, ?)').run(key, request, this.clock() + this.ttl);
      return found;
    });
    if (kept) {
      if (kept.request !== request) throw new Conflict(key);
      if (kept.answer !== null) return JSON.parse(kept.answer);
      if (this.here.has(key)) return this.here.get(key);
      throw new Running(key);
    }
    const answer = (async () => call())();
    this.here.set(key, answer);
    try {
      const text = JSON.stringify(await answer) ?? 'null';
      this.db.prepare('INSERT OR REPLACE INTO answers VALUES (?, ?, ?, ?)').run(key, request, text, this.clock() + this.ttl);
    } catch (error) {
      this.db.prepare('DELETE FROM answers WHERE key = ?').run(key);
      throw error;
    } finally {
      this.here.delete(key);
    }
    return answer;
  }

  // Answers that are kept.
  size() {
    return this.change(() => this.db.prepare('SELECT count(*) AS n FROM answers').get().n);
  }

  close() {
    this.db.close();
  }

  // One step for whoever else has the file open. What is over is forgotten before it.
  change(work) {
    this.db.exec('BEGIN IMMEDIATE');
    try {
      this.db.prepare('DELETE FROM answers WHERE until <= ?').run(this.clock());
      const result = work();
      this.db.exec('COMMIT');
      return result;
    } catch (error) {
      this.db.exec('ROLLBACK');
      throw error;
    }
  }
}
