import test from 'node:test';
import assert from 'node:assert/strict';
// document, click and press; before the table, since React looks for a page when it is loaded.
import {} from './small_document.js';
import { show } from '../../data_table.js';

const columns = [{ field: 'name', title: 'Name' }, { field: 'size', title: 'Size' }];
const notes = [{ id: 1, name: 'pear', size: 10 }, { id: 2, name: 'Apple', size: 9 }, { id: 3, name: 'fig', size: 100 }, { id: 4, name: 'date', size: 9 }];

function table(rows = notes, options = {}, cols = columns) {
  const place = document.body.appendChild(document.createElement('div'));
  const view = show(place, rows, cols, options);
  const all = (selector) => place.querySelectorAll(selector);
  return {
    place, view, all,
    lines: () => all('tbody tr'),
    names: () => all('tbody tr').map((line) => line.childNodes[0].textContent).join(' '),
    head: (title) => all('th button').find((one) => one.textContent === title),
    button: (label) => all('button').find((one) => one.getAttribute('aria-label') === label),
    status: () => all('[role=status]')[0]?.textContent,
    chosen: () => all('tbody tr').filter((line) => line.getAttribute('aria-selected') === 'true').map((line) => line.childNodes[0].textContent),
    here: () => document.activeElement?.childNodes[0]?.textContent,
  };
}
const many = (count) => Array.from({ length: count }, (_, i) => ({ id: i, name: `n${i}`, size: i }));

test('data_table.G1 a press on a title sorts by it, the next one turns the order around', async () => {
  const t = table();
  assert.equal(t.names(), 'pear Apple fig date');
  await click(t.head('Name'));
  assert.equal(t.names(), 'Apple date fig pear');
  await click(t.head('Name'));
  assert.equal(t.names(), 'pear fig date Apple');
  await click(t.head('Size'));
  assert.equal(t.names(), 'Apple date pear fig');
  t.lines()[2].focus();
  await press(document.activeElement, 'ArrowDown');
  await click(t.head('Size'));
  assert.deepEqual(t.lines().map((line) => line.getAttribute('tabindex')), ['0', '-1', '-1', '-1']); // the keyboard begins at the top again
});

test('data_table.G1 numbers are sorted as numbers, rows that are equal keep their order', async () => {
  const t = table(notes, { sorted: { field: 'size', down: true } });
  assert.equal(t.names(), 'fig pear Apple date');
  const texts = table([{ id: 1, name: 'a10' }, { id: 2, name: 'a9' }], { sorted: { field: 'name' } });
  assert.equal(texts.names(), 'a9 a10');
  assert.equal(notes.map((n) => n.id).join(''), '1234'); // the rows that were handed in are not moved
  assert.equal(t.all('table')[0].parentNode.getAttribute('class'), 'data-table'); // the look: numbers stand to the right
  for (const cells of [t.all('th'), t.lines()[0].childNodes]) assert.deepEqual(cells.map((cell) => cell.getAttribute('class') ?? ''), ['', 'number']);
});

test('data_table.G1 what is missing stands at the end both ways', async () => {
  const rows = [{ id: 1, name: 'x' }, { id: 2, name: 'b', size: 2 }, { id: 3, name: 'y', size: null }, { id: 4, name: 'a', size: 1 }, { id: 5, name: 'z', size: NaN }];
  const t = table(rows, { sorted: { field: 'size' } });
  assert.equal(t.names(), 'a b x y z');
  await click(t.head('Size'));
  assert.equal(t.names(), 'b a x y z');
  assert.deepEqual(t.lines().map((line) => line.childNodes[1].textContent), ['2', '1', '', '', '']);
});

test('data_table.G2 a page holds no more rows than were asked for', async () => {
  const t = table(many(7), { size: 3 });
  assert.equal(t.names(), 'n0 n1 n2');
  assert.equal(t.status(), 'Page 1 of 3');
  await click(t.button('Next page'));
  await click(t.button('Next page'));
  assert.equal(t.names(), 'n6');
  assert.equal(t.status(), 'Page 3 of 3');
  await click(t.button('Next page'));
  assert.equal(t.names(), 'n6');
  await click(t.button('Previous page'));
  assert.equal(t.names(), 'n3 n4 n5');
  assert.equal(table(many(20)).status(), undefined); // one page needs no buttons
  assert.equal(table(many(21)).status(), 'Page 1 of 2');
});

test('data_table.G2 the ends of the pages cannot be passed', () => {
  const t = table(many(4), { size: 3 });
  assert.equal(t.button('Previous page').disabled, true);
  assert.equal(t.button('Next page').disabled, false);
});

test('data_table.G2 a page that is gone gives way to the last one, another order begins at the first', async () => {
  const t = table(many(7), { size: 3 });
  await click(t.button('Next page'));
  await click(t.button('Next page'));
  t.view.update(many(4));
  assert.equal(t.names(), 'n3');
  assert.equal(t.status(), 'Page 2 of 2');
  await click(t.head('Name'));
  assert.equal(t.names(), 'n0 n1 n2');
});

test('data_table.G3 one row is chosen at most and the program is told', async () => {
  const told = [];
  const t = table(notes, { onChoose: (key, row) => told.push([key, row.name]) });
  assert.deepEqual(t.chosen(), []);
  assert.equal(t.view.chosen(), undefined);
  await click(t.lines()[0]);
  await click(t.lines()[2]);
  assert.deepEqual(t.chosen(), ['fig']);
  assert.equal(t.view.chosen(), 3);
  assert.deepEqual(told, [[1, 'pear'], [3, 'fig']]);
});

test('data_table.G3 rows without a key are never all chosen', async () => {
  const t = table([{ name: 'a' }, { name: 'b' }]);
  assert.deepEqual(t.chosen(), []);
  await click(t.lines()[0]);
  assert.deepEqual(t.chosen(), []);
});

test('data_table.G3 the choice follows its row and goes with it', async () => {
  const t = table(notes, { chosen: 2, size: 2 });
  assert.deepEqual(t.chosen(), ['Apple']);
  await click(t.head('Size'));
  assert.deepEqual(t.chosen(), ['Apple']);
  await click(t.button('Next page'));
  assert.deepEqual(t.chosen(), []);
  assert.equal(t.view.chosen(), 2);
  t.view.update(notes.filter((n) => n.id !== 2));
  assert.equal(t.view.chosen(), undefined);
  t.view.update(notes);
  assert.equal(t.view.chosen(), undefined);
  assert.equal(table(notes, { chosen: 9 }).view.chosen(), undefined); // there is no such row
});

test('data_table.G4 an empty table says so', () => {
  const t = table([]);
  assert.equal(t.names(), 'Nothing here');
  assert.equal(t.lines()[0].childNodes[0].getAttribute('colspan'), '2');
  assert.equal(t.status(), undefined);
  assert.equal(table([], { words: { empty: 'Заметок нет' } }).names(), 'Заметок нет');
  t.view.update(notes);
  assert.equal(t.lines().length, 4);
});

test('data_table.G4 what a column makes of a value is a text, whatever it is', () => {
  const text = { whole: (v) => Math.round(v), none: () => null, no: () => false, many: () => [1, 2] };
  const t = table([{ id: 1, size: 1.2 }], {}, Object.entries(text).map(([title, how]) => ({ field: 'size', title, text: how })));
  assert.deepEqual(t.lines()[0].childNodes.map((cell) => cell.textContent), ['1', '', 'false', '1,2']);
  assert.equal(table([{ id: 1 }], {}, [{ title: 'Number', text: () => 'x' }]).names(), 'x'); // a column of no field
});

test('data_table.G4 a value is shown as text and never read as HTML', () => {
  const t = table([{ id: 1, name: '<img src=x onerror=alert(1)>', size: 0 }]);
  const [name, size] = t.lines()[0].childNodes;
  assert.equal(name.textContent, '<img src=x onerror=alert(1)>');
  assert.equal(t.all('img').length, 0);
  assert.equal(size.textContent, '0');
  const own = table([{ id: 1, name: 'a', size: 5 }], {}, [{ field: 'size', title: 'Size', text: (value, row) => `${value} of ${row.name}` }]);
  assert.equal(own.names(), '5 of a');
});

test('data_table.G5 the arrows go from row to row, Enter and Space choose', async () => {
  const t = table();
  t.lines()[0].focus();
  await press(document.activeElement, 'ArrowDown');
  assert.equal(t.here(), 'Apple');
  await press(document.activeElement, 'End');
  assert.equal(t.here(), 'date');
  await press(document.activeElement, 'ArrowDown');
  assert.equal(t.here(), 'date');
  const event = await press(document.activeElement, 'Enter');
  assert.equal(event.defaultPrevented, true);
  assert.equal(t.view.chosen(), 4);
  await press(document.activeElement, 'ArrowUp');
  await press(document.activeElement, ' ');
  assert.equal(t.view.chosen(), 3);
  await press(document.activeElement, 'Home');
  await press(document.activeElement, 'ArrowUp');
  assert.equal(t.here(), 'pear');
  assert.equal((await press(document.activeElement, 'x')).defaultPrevented, false);
});

test('data_table.G5 other rows leave the keyboard a place in the table and take it from nobody', async () => {
  const t = table();
  t.lines()[0].focus();
  await press(document.activeElement, 'End');
  t.view.update(notes.slice(0, 2));
  assert.deepEqual(t.lines().map((line) => line.getAttribute('tabindex')), ['-1', '0']);
  assert.equal(t.here(), 'Apple'); // its row is gone
  t.head('Name').focus();
  t.view.update(notes);
  assert.ok(document.activeElement === t.head('Name'));
  const pages = table(many(5), { size: 2 });
  pages.button('Next page').focus();
  pages.view.update(many(2));
  assert.equal(pages.here(), 'n0'); // the button is gone
});

test('data_table.G5 the pages turn from the keyboard, the way back into the table is one step', async () => {
  const t = table(many(5), { size: 2 });
  t.lines()[1].focus();
  await press(document.activeElement, 'PageDown');
  assert.equal(t.names(), 'n2 n3');
  assert.equal(t.here(), 'n2');
  await press(document.activeElement, 'PageUp');
  assert.equal(t.here(), 'n0');
  assert.deepEqual(t.lines().map((line) => line.getAttribute('tabindex')), ['0', '-1']);
  await press(document.activeElement, 'ArrowDown');
  assert.deepEqual(t.lines().map((line) => line.getAttribute('tabindex')), ['-1', '0']);
});

test('data_table.G5 who presses a button of the pages stays on it, at the end they go on in the table', async () => {
  const t = table(many(5), { size: 2 });
  t.button('Next page').focus();
  await click(document.activeElement);
  assert.ok(document.activeElement === t.button('Next page'));
  await click(document.activeElement);
  assert.equal(t.here(), 'n4');
  t.button('Previous page').focus();
  await click(document.activeElement);
  await click(document.activeElement);
  assert.equal(t.here(), 'n0');
});

test('data_table.G6 a screen reader hears what the table is, how it is sorted and where one is', async () => {
  const t = table(many(5), { size: 2, label: 'Notes' });
  const grid = t.all('table')[0];
  assert.deepEqual(['role', 'aria-label', 'aria-rowcount'].map((name) => grid.getAttribute(name)), ['grid', 'Notes', '6']);
  const sorts = () => t.all('th').map((one) => one.getAttribute('aria-sort'));
  assert.deepEqual(sorts(), ['none', 'none']);
  t.head('Size').focus();
  await click(t.head('Size'));
  assert.deepEqual(sorts(), ['none', 'ascending']);
  assert.ok(document.activeElement === t.head('Size'));
  await click(t.head('Size'));
  assert.deepEqual(sorts(), ['none', 'descending']);
  await click(t.button('Next page'));
  assert.deepEqual(t.lines().map((line) => line.getAttribute('aria-rowindex')), ['4', '5']);
  assert.equal(t.status(), 'Page 2 of 3');
});

test('data_table.G6 the table leaves nothing behind when it is closed', () => {
  const place = document.body.appendChild(document.createElement('div'));
  place.append('Notes of today');
  const view = show(place, notes, columns);
  assert.ok(place.textContent.startsWith('Notes of today')); // what stood there stays
  assert.equal(place.querySelectorAll('table').length, 1);
  view.close();
  assert.equal(place.textContent, 'Notes of today');
  assert.equal(place.childNodes.length, 1);
});
