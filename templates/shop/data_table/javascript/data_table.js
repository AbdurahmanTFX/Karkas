// Shows rows as a table a person can sort, page through and choose a row of, with the mouse and with the keyboard. No library.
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

// place: the element the table goes into. rows: objects. columns: [{ field: 'name', title: 'Name', text: (value, row) => '...' }], `text` may be
// left out. Of the options everything may be left out: key: (row) => row.id, another one for each row; size: rows on a page;
// sorted: { field, down }; chosen: the key of a row; onChoose(key, row); label: what the table is, for a screen reader; words: texts of our own.
export function show(place, rows, columns, { key = (row) => row.id, size = 20, sorted, chosen, onChoose = () => {}, label = 'Table', words } = {}) {
  const say = { ...WORDS, ...words };
  const document = place.ownerDocument;
  const root = document.createElement('div');
  let page = 0;
  let at = 0; // the row of the page the keyboard is on
  let turns = {}; // -1 and 1: the buttons that turn the page

  const make = (tag, attributes = {}, inside = []) => {
    const element = document.createElement(tag);
    for (const [name, value] of Object.entries(attributes)) {
      if (value !== undefined) element.setAttribute(name, value);
    }
    if (typeof inside === 'string') element.textContent = inside;
    else element.append(...inside);
    return element;
  };
  const button = (text, act, attributes) => {
    const element = make('button', { type: 'button', ...attributes }, text);
    element.addEventListener('click', act);
    return element;
  };

  function draw(focus) {
    const all = ordered(rows, sorted);
    const pages = Math.ceil(all.length / size);
    page = Math.max(Math.min(page, pages - 1), 0);
    const shown = all.slice(page * size, (page + 1) * size);
    at = Math.min(Math.max(at, 0), Math.max(0, shown.length - 1));
    if (chosen !== undefined && !rows.some((row) => key(row) === chosen)) chosen = undefined;
    const numeric = new Set(columns.filter(({ field }) => rows.some((row) => typeof row[field] === 'number')).map(({ field }) => field));

    const head = columns.map(({ field, title }) => {
      const way = sorted && sorted.field === field ? (sorted.down ? 'descending' : 'ascending') : 'none';
      const sort = button(title, () => {
        sorted = { field, down: way === 'ascending' };
        page = 0;
        at = 0;
        draw(() => root.querySelectorAll('th button')[columns.findIndex((column) => column.field === field)]);
      });
      return make('th', { scope: 'col', 'aria-sort': way, class: numeric.has(field) ? 'number' : undefined }, [sort]);
    });
    const body = shown.map((row, i) => {
      const cells = columns.map(({ field, text = (value) => (missing(value) ? '' : value) }) => (
        make('td', { class: numeric.has(field) ? 'number' : undefined }, String(text(row[field], row) ?? ''))));
      const line = make('tr', {
        'aria-selected': String(chosen !== undefined && key(row) === chosen), 'aria-rowindex': String(page * size + i + 2), tabindex: i === at ? '0' : '-1',
      }, cells);
      line.addEventListener('click', () => choose(row, i));
      line.addEventListener('keydown', (event) => press(event, row, i, shown.length));
      return line;
    });
    if (body.length === 0) body.push(make('tr', {}, [make('td', { colspan: String(columns.length), class: 'empty' }, say.empty)]));

    const parts = [
      make('style', {}, STYLE),
      make('table', { role: 'grid', 'aria-label': label, 'aria-rowcount': String(rows.length + 1) }, [make('thead', {}, [make('tr', {}, head)]), make('tbody', {}, body)]),
    ];
    if (pages > 1) {
      // Who presses one of them stays on it, at the end of the way they go on in the table.
      const turning = (text, by, says, over) => button(text, () => turn(by, () => (turns[by].disabled ? line() : turns[by])), { 'aria-label': says, disabled: over ? '' : undefined });
      turns = { [-1]: turning('‹', -1, say.back, page === 0), 1: turning('›', 1, say.next, page === pages - 1) };
      parts.push(make('div', { class: 'pages' }, [turns[-1], make('span', { role: 'status' }, say.page(page + 1, pages)), turns[1]]));
    }
    root.replaceChildren(...parts);
    focus?.()?.focus();
  }

  const line = () => root.querySelectorAll('tbody tr')[at];

  function choose(row, i) {
    at = i;
    chosen = key(row);
    draw(line);
    onChoose(chosen, row);
  }
  function turn(by, focus) {
    page += by;
    at = 0;
    draw(focus);
  }
  function press(event, row, i, count) {
    const to = { ArrowDown: i + 1, ArrowUp: i - 1, Home: 0, End: count - 1 }[event.key];
    if (to !== undefined) {
      at = to;
      draw(line);
    } else if (event.key === 'PageDown' || event.key === 'PageUp') turn(event.key === 'PageDown' ? 1 : -1, line);
    else if (event.key === 'Enter' || event.key === ' ') choose(row, i);
    else return;
    event.preventDefault();
  }

  root.setAttribute('class', 'data-table');
  place.append(root);
  draw();
  return {
    // Other rows in the same table: the order, the page and the chosen row stay where they can.
    update(others) {
      const inside = root.contains(document.activeElement);
      const buttons = () => [...root.querySelectorAll('button')];
      const pressed = buttons().indexOf(document.activeElement);
      rows = others;
      draw(inside ? () => buttons().find((one, i) => i === pressed && !one.disabled) ?? line() : undefined);
    },
    chosen: () => chosen, // the key, undefined when no row is
    close: () => root.remove(),
  };
}
