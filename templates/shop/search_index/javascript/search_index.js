// Finds the texts that hold every word of a query, the last word may be unfinished. In memory.
export class SearchIndex {
  constructor() {
    this.texts = new Map(); // id -> word -> how often, in the order they were added
  }

  // In place of an older text of this id.
  add(id, text) {
    const counts = new Map();
    for (const word of wordsOf(text)) counts.set(word, (counts.get(word) ?? 0) + 1);
    this.texts.delete(id);
    this.texts.set(id, counts);
  }

  remove(id) {
    return this.texts.delete(id);
  }

  // The ids, the best first.
  find(query) {
    const words = wordsOf(query);
    if (words.length === 0) return [];
    const last = words.pop();
    const found = [];
    for (const [id, counts] of this.texts) {
      const times = words.map((word) => counts.get(word) ?? 0);
      times.push([...counts].filter(([word]) => word.startsWith(last)).reduce((sum, [, count]) => sum + count, 0));
      if (times.every((count) => count > 0)) found.push({ id, score: times.reduce((sum, count) => sum + count, 0) });
    }
    return found.sort((a, b) => b.score - a.score).map(({ id }) => id);
  }
}

const wordsOf = (text) => text.toLowerCase().match(/[\p{L}\p{M}\p{N}]+/gu) ?? [];
