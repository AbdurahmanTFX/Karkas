// Pages of two; between the first and the second page one item goes and another one comes.
import { page } from '../pager.js';

const notes = [[1, 'bread'], [3, 'tea'], [4, 'salt'], [6, 'jam'], [8, 'milk']];
let after;
do {
  const found = page(notes, ([number]) => number, after, 2);
  console.log(found.items.map(([, text]) => text), 'next:', found.next);
  if (after === undefined) {
    notes.splice(0, 1, [2, 'sugar']);
    console.log('  bread went, sugar came');
  }
  after = found.next;
} while (after !== undefined);
