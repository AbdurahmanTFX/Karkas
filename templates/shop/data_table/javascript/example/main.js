// Notes in a table: sorted by their length, one of them chosen. Open index.html beside this file over a local server.
import { show } from '../data_table.js';

const notes = [
  { id: 1, title: 'Shopping', words: 12, changed: '2026-12-30' },
  { id: 2, title: 'A letter to the bank', words: 240, changed: '2026-12-28' },
  { id: 3, title: 'Ideas', words: 1800, changed: '2026-12-31' },
  { id: 4, title: 'Books to read', words: 95 },
];
const columns = [
  { field: 'title', title: 'Note' },
  { field: 'words', title: 'Words', text: (words) => words.toLocaleString('en') },
  { field: 'changed', title: 'Changed' },
];

if (globalThis.document) {
  const said = document.querySelector('output');
  show(document.querySelector('main'), notes, columns, {
    label: 'Notes', size: 3, sorted: { field: 'words', down: true }, chosen: 2, onChoose: (key, note) => { said.textContent = `chosen: ${note.title}`; },
  });
} else {
  console.log(`a table of ${notes.length} notes needs a page: open index.html`);
}
