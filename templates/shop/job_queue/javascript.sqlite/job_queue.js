// Holds jobs for workers: the urgent first, a failed one again, a lost one to somebody else. In a file of SQLite, which comes with Node
// 22.13 and later: a restart loses none, and several processes may work on them. A job is what JSON can write.
import { DatabaseSync } from 'node:sqlite';

const wallSeconds = () => Date.now() / 1000;

export class JobQueue {
  // A job is given at most `attempts` times; a worker has `time` seconds to answer. `path`: the file; without one the jobs end with the
  // program.
  constructor(attempts, time, clock = wallSeconds, path = ':memory:') {
    this.attempts = attempts;
    this.time = time;
    this.clock = clock;
    this.db = new DatabaseSync(path);
    // until: of the worker who has it, nothing while it waits; turn: the order of those that wait and of the dead
    this.db.exec(`PRAGMA busy_timeout = 5000; PRAGMA journal_mode = WAL;
      CREATE TABLE IF NOT EXISTS jobs (id INTEGER PRIMARY KEY AUTOINCREMENT, job TEXT NOT NULL, urgency REAL NOT NULL,
        attempt INTEGER NOT NULL DEFAULT 0, turn INTEGER NOT NULL, until REAL, dead INTEGER NOT NULL DEFAULT 0);
      CREATE INDEX IF NOT EXISTS jobs_next ON jobs (dead, until, urgency DESC, turn);
      CREATE INDEX IF NOT EXISTS jobs_turn ON jobs (turn);`);
  }

  add(job, urgency = 0) {
    return this.change(() => Number(this.db.prepare('INSERT INTO jobs (job, urgency, turn) VALUES (?, ?, ?)').run(JSON.stringify(job), urgency, this.turn()).lastInsertRowid));
  }

  // { id, attempt, job }, undefined when nothing waits.
  take() {
    return this.change(() => {
      const now = this.clock();
      for (const lost of this.db.prepare('SELECT id, attempt FROM jobs WHERE dead = 0 AND until <= ? ORDER BY until, id').all(now)) this.again(lost);
      const found = this.db.prepare('SELECT id, attempt, job FROM jobs WHERE dead = 0 AND until IS NULL ORDER BY urgency DESC, turn LIMIT 1').get();
      if (!found) return undefined;
      const attempt = found.attempt + 1;
      this.db.prepare('UPDATE jobs SET attempt = ?, until = ? WHERE id = ?').run(attempt, now + this.time, found.id);
      return { id: found.id, attempt, job: JSON.parse(found.job) };
    });
  }

  // False: it was given to somebody else meanwhile.
  done(taken) {
    return this.change(() => this.owns(taken) && this.db.prepare('DELETE FROM jobs WHERE id = ?').run(taken.id).changes > 0);
  }

  // The job comes again, or is dead when its attempts are used up. False: it was given to somebody else meanwhile.
  failed(taken) {
    return this.change(() => {
      if (!this.owns(taken)) return false;
      this.again(taken);
      return true;
    });
  }

  // The jobs whose every attempt was used.
  dead() {
    return this.db.prepare('SELECT job FROM jobs WHERE dead = 1 ORDER BY turn').all().map(({ job }) => JSON.parse(job));
  }

  // Waiting and taken.
  size() {
    return this.db.prepare('SELECT count(*) AS n FROM jobs WHERE dead = 0').get().n;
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

  turn() {
    return this.db.prepare('SELECT coalesce(max(turn), 0) + 1 AS n FROM jobs').get().n;
  }

  again({ id, attempt }) {
    this.db.prepare('UPDATE jobs SET until = NULL, turn = ?, dead = ? WHERE id = ?').run(this.turn(), attempt < this.attempts ? 0 : 1, id);
  }

  owns(taken) {
    return this.db.prepare('SELECT 1 FROM jobs WHERE id = ? AND attempt = ? AND dead = 0 AND until IS NOT NULL').get(taken.id, taken.attempt) !== undefined;
  }
}
