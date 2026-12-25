// Remembers who is signed in by a random token, for a limited time. In a file of SQLite, which comes with Node 22.13 and later: a restart
// signs nobody out, and several processes may share them. The file holds hashes of the tokens, so whoever reads it cannot sign in with
// them. A user is what JSON can write.
import { createHash, randomBytes } from 'node:crypto';
import { DatabaseSync } from 'node:sqlite';

const wallSeconds = () => Date.now() / 1000;
const randomToken = () => randomBytes(32).toString('hex');
const hashOf = (token) => createHash('sha256').update(String(token)).digest('hex');

export class Sessions {
  // A session ends `idle` seconds after its last use and `longest` seconds after it was opened. `path`: the file; without one the sessions
  // end with the program.
  constructor(idle, longest, clock = wallSeconds, tokens = randomToken, path = ':memory:') {
    this.idle = idle;
    this.longest = longest;
    this.clock = clock;
    this.tokens = tokens;
    this.db = new DatabaseSync(path);
    this.db.exec(`PRAGMA busy_timeout = 5000; PRAGMA journal_mode = WAL;
      CREATE TABLE IF NOT EXISTS sessions (token TEXT PRIMARY KEY, user TEXT NOT NULL, opened REAL NOT NULL, ends REAL NOT NULL);
      CREATE INDEX IF NOT EXISTS sessions_ends ON sessions (ends);
      CREATE INDEX IF NOT EXISTS sessions_user ON sessions (user);`);
  }

  // The token.
  open(user) {
    return this.change(() => {
      const taken = this.db.prepare('SELECT 1 FROM sessions WHERE token = ?');
      let token = this.tokens();
      while (taken.get(hashOf(token))) token = this.tokens();
      const now = this.clock();
      this.db.prepare('INSERT INTO sessions VALUES (?, ?, ?, ?)').run(hashOf(token), JSON.stringify(user), now, now + Math.min(this.idle, this.longest));
      return token;
    });
  }

  // The user, undefined when no such session is open. Counts as a use.
  find(token) {
    return this.change(() => {
      const found = this.db.prepare('SELECT user FROM sessions WHERE token = ?').get(hashOf(token));
      this.db.prepare('UPDATE sessions SET ends = min(?, opened + ?) WHERE token = ?').run(this.clock() + this.idle, this.longest, hashOf(token));
      return found && JSON.parse(found.user);
    });
  }

  close(token) {
    return this.change(() => this.db.prepare('DELETE FROM sessions WHERE token = ?').run(hashOf(token)).changes > 0);
  }

  // How many there were.
  closeAll(user) {
    return this.change(() => this.db.prepare('DELETE FROM sessions WHERE user = ?').run(JSON.stringify(user)).changes);
  }

  size() {
    return this.change(() => this.db.prepare('SELECT count(*) AS n FROM sessions').get().n);
  }

  // One step for whoever else has the file open. Sessions that ended are gone before it.
  change(work) {
    this.db.exec('BEGIN IMMEDIATE');
    try {
      this.db.prepare('DELETE FROM sessions WHERE ends <= ?').run(this.clock());
      const result = work();
      this.db.exec('COMMIT');
      return result;
    } catch (error) {
      this.db.exec('ROLLBACK');
      throw error;
    }
  }
}
