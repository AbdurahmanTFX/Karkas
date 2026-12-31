// Shows rows as a table a person can sort, page through and choose a row of, with the mouse and with the keyboard. A component of React.
import { createElement as h, useEffect, useRef, useState } from 'react';
import { flushSync } from 'react-dom';
import { createRoot } from 'react-dom/client';

const WORDS = { empty: 'Nothing here', back: 'Previous page', next: 'Next page', page: (now, all) => `Page ${now} of ${all}` };

// The page may set --table-line, --table-chosen, --table-hover and --table-focus; the font and the colour of the text are its own.
const STYLE = `.data-table table { width: 100%; border-collapse: collapse; }
.data-table th, .data-table td { padding: 0.5em 0.75em; text-align: left; border-bottom: 1px solid var(--table-line, #8884); }
.data-table .number { text-align: right; font-variant-numeric: tabular-nums; }
.data-table button { font: inherit; color: inherit; background: none; border: 0; padding: 0.25em 0.5em; cursor: pointer; }
.data-table th button { padding: 0; font-weight: 600; }
.data-table button:disabled { opacity: 0.4; cursor: default; }
.data-table [aria-sort=ascending] button::after { content: ' ↑'; }
.data-table [aria-sort=descending] button::after { content: ' ↓'; }
.data-table tbody tr { cursor: pointer; }
.data-table tbody tr:hover { background: var(--table-hover, #8881); }
.data-table tbody tr[aria-selected=true] { background: var(--table-chosen, #38f3); }
.data-table :focus-visible { outline: 2px solid var(--table-focus, #38f); outline-offset: -2px; }
.data-table .pages { display: flex; align-items: center; justify-content: flex-end; gap: 0.5em; padding: 0.5em 0; }
.data-table .empty { padding: 2em; text-align: center; opacity: 0.7; cursor: default; }`;

const texts = new Intl.Collator(undefined, { numeric: true, sensitivity: 'base' });
const missing = (value) => value === null || value === undefined || value === '' || Number.isNaN(value);

// Small before large, words as in a dictionary, what is missing at the end whichever way the column is sorted.
function ordered(rows, sorted) {
  if (!sorted) return rows;
  const { field, down } = sorted;
  return [...rows].sort((left, right) => {
    const [a, b] = [left[field], right[field]];
    if (missing(a) || missing(b)) return missing(a) - missing(b);
    const by = typeof a === 'string' || typeof b === 'string' ? texts.compare(a, b) : a - b;
    return down ? -by : by;
  });
}

// rows: objects. columns: [{ field: 'name', title: 'Name', text: (value, row) => '...' }], `text` may be left out, and so may everything below:
// keyOf: (row) => row.id, another one for each row; size: rows on a page; sorted: { field, down } and chosen, the key of a row, to begin with;
// onChoose(key, row); label: what the table is, for a screen reader; words: texts of our own.
export function DataTable({ rows, columns, keyOf = (row) => row.id, size = 20, sorted: first, chosen: begin, onChoose = () => {}, label = 'Table', words }) {
  const say = { ...WORDS, ...words };
  const [sorted, setSorted] = useState(first);
  const [asked, setPage] = useState(0);
  const [on, setOn] = useState(0); // the row of the page the keyboard is on
  const [picked, setPicked] = useState(begin);
  const root = useRef(null);
  const body = useRef(null);
  const moved = useRef(false); // the keyboard goes where `on` says after the next drawing

  const pages = Math.ceil(rows.length / size);
  const page = Math.max(Math.min(asked, pages - 1), 0);
  const shown = ordered(rows, sorted).slice(page * size, (page + 1) * size);
  const at = Math.min(on, Math.max(0, shown.length - 1));
  const chosen = rows.some((row) => keyOf(row) === picked) ? picked : undefined;
  const numeric = new Set(columns.filter(({ field }) => rows.some((row) => typeof row[field] === 'number')).map(({ field }) => field));

  const active = root.current?.ownerDocument.activeElement; // before this drawing
  const held = root.current?.contains(active) ? active : undefined;

  useEffect(() => {
    if (chosen !== picked) setPicked(chosen); // its row is gone: it is not chosen when it comes back
    if (page !== asked) setPage(page);
    // Whose row or button is gone or cannot be pressed any more goes on in the table.
    if (moved.current || (held && (held.disabled || !root.current.contains(held)))) body.current.querySelectorAll('tr')[at]?.focus();
    moved.current = false;
  });

  const go = (to) => {
    moved.current = true;
    setOn(Math.min(Math.max(to, 0), shown.length - 1));
  };
  const turn = (by, inside) => {
    moved.current = inside;
    setPage(Math.min(Math.max(page + by, 0), pages - 1));
    setOn(0);
  };
  const choose = (row, i) => {
    go(i);
    setPicked(keyOf(row));
    onChoose(keyOf(row), row);
  };
  const press = (event, row, i) => {
    const to = { ArrowDown: i + 1, ArrowUp: i - 1, Home: 0, End: shown.length - 1 }[event.key];
    if (to !== undefined) go(to);
    else if (event.key === 'PageDown' || event.key === 'PageUp') turn(event.key === 'PageDown' ? 1 : -1, true);
    else if (event.key === 'Enter' || event.key === ' ') choose(row, i);
    else return;
    event.preventDefault();
  };

  const head = columns.map(({ field, title }, i) => {
    const way = sorted && sorted.field === field ? (sorted.down ? 'descending' : 'ascending') : 'none';
    const sort = () => {
      setSorted({ field, down: way === 'ascending' });
      setPage(0);
      setOn(0);
    };
    return h('th', { key: i, scope: 'col', 'aria-sort': way, className: numeric.has(field) ? 'number' : undefined }, h('button', { type: 'button', onClick: sort }, title));
  });
  const lines = shown.map((row, i) => h(
    'tr',
    {
      key: keyOf(row) ?? i, 'aria-selected': chosen !== undefined && keyOf(row) === chosen, 'aria-rowindex': page * size + i + 2, tabIndex: i === at ? 0 : -1,
      onClick: () => choose(row, i), onKeyDown: (event) => press(event, row, i),
    },
    columns.map(({ field, text = (value) => (missing(value) ? '' : value) }, column) => (
      h('td', { key: column, className: numeric.has(field) ? 'number' : undefined }, String(text(row[field], row) ?? '')))),
  ));
  const none = h('tr', null, h('td', { colSpan: columns.length, className: 'empty' }, say.empty));
  return h(
    'div',
    { className: 'data-table', ref: root },
    h('style', null, STYLE),
    h('table', { role: 'grid', 'aria-label': label, 'aria-rowcount': rows.length + 1 }, h('thead', null, h('tr', null, head)), h('tbody', { ref: body }, lines.length > 0 ? lines : none)),
    pages > 1 && h(
      'div',
      { className: 'pages' },
      h('button', { type: 'button', 'aria-label': say.back, disabled: page === 0, onClick: () => turn(-1) }, '‹'),
      h('span', { role: 'status' }, say.page(page + 1, pages)),
      h('button', { type: 'button', 'aria-label': say.next, disabled: page === pages - 1, onClick: () => turn(1) }, '›'),
    ),
  );
}

// The same table in an element of a page that is not made with React. `key` of the options is `keyOf` of the component.
export function show(place, rows, columns, { key = (row) => row.id, onChoose = () => {}, ...options } = {}) {
  const own = place.appendChild(place.ownerDocument.createElement('div')); // what stands in the place stays
  const root = createRoot(own);
  let now = rows;
  let chosen = options.chosen;
  const draw = () => flushSync(() => root.render(h(DataTable, {
    ...options, rows: now, columns, keyOf: key, onChoose: (picked, row) => {
      chosen = picked;
      onChoose(picked, row);
    },
  })));
  const kept = () => {
    if (!now.some((row) => key(row) === chosen)) chosen = undefined;
  };
  kept();
  draw();
  return {
    // Other rows in the same table: the order, the page and the chosen row stay where they can.
    update(others) {
      now = others;
      kept();
      draw();
    },
    chosen: () => chosen, // the key, undefined when no row is
    close: () => {
      root.unmount();
      own.remove();
    },
  };
}
