// Finds the texts that hold every word of a query, the last word may be unfinished. In a file of SQLite, which comes with Node 22.13 and
// later: the index is there after a restart and may be larger than the memory. An id is what JSON can write.
import { DatabaseSync } from 'node:sqlite';

export class SearchIndex {
  // `path`: the file; without one the index ends with the program.
  constructor(path = ':memory:') {
    this.db = new DatabaseSync(path);
    // n: the order the texts were added in
    this.db.exec(`PRAGMA busy_timeout = 5000; PRAGMA journal_mode = WAL;
      CREATE TABLE IF NOT EXISTS texts (n INTEGER PRIMARY KEY AUTOINCREMENT, id TEXT NOT NULL UNIQUE);
      CREATE TABLE IF NOT EXISTS words (word TEXT, n INTEGER, times INTEGER NOT NULL, PRIMARY KEY (word, n)) WITHOUT ROWID;
      CREATE INDEX IF NOT EXISTS words_of_text ON words (n);`);
  }

  // In place of an older text of this id.
  add(id, text) {
    const counts = new Map();
    for (const word of wordsOf(text)) counts.set(word, (counts.get(word) ?? 0) + 1);
    this.change(() => {
      this.drop(id);
      const n = this.db.prepare('INSERT INTO texts (id) VALUES (?)').run(JSON.stringify(id)).lastInsertRowid;
      const insert = this.db.prepare('INSERT INTO words VALUES (?, ?, ?)');
      for (const [word, times] of counts) insert.run(word, n, times);
    });
  }

  remove(id) {
    return this.change(() => this.drop(id));
  }

  // The ids, the best first.
  find(query) {
    const words = wordsOf(query);
    if (words.length === 0) return [];
    const last = words.pop();
    const begins = this.db.prepare('SELECT n, sum(times) AS times FROM words WHERE word >= ? AND word < ? GROUP BY n').all(last, `${last}\u{10ffff}`);
    let score = new Map(begins.map(({ n, times }) => [n, times]));
    const whole = this.db.prepare('SELECT n, times FROM words WHERE word = ?');
    for (const word of words) {
      const found = whole.all(word).filter(({ n }) => score.has(n));
      score = new Map(found.map(({ n, times }) => [n, score.get(n) + times]));
    }
    const idOf = this.db.prepare('SELECT id FROM texts WHERE n = ?');
    return [...score].sort(([a, x], [b, y]) => y - x || a - b).map(([n]) => JSON.parse(idOf.get(n).id));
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

  drop(id) {
    const found = this.db.prepare('SELECT n FROM texts WHERE id = ?').get(JSON.stringify(id));
    if (!found) return false;
    this.db.prepare('DELETE FROM words WHERE n = ?').run(found.n);
    this.db.prepare('DELETE FROM texts WHERE n = ?').run(found.n);
    return true;
  }
}

const wordsOf = (text) => text.toLowerCase().match(/[\p{L}\p{M}\p{N}]+/gu) ?? [];
