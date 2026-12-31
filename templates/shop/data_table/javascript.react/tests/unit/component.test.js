import test from 'node:test';
import assert from 'node:assert/strict';
import {} from './small_document.js'; // document, click and press
import { StrictMode, createElement as h } from 'react';
import { flushSync } from 'react-dom';
import { createRoot } from 'react-dom/client';
import { DataTable } from '../../data_table.js';

const columns = [{ field: 'name', title: 'Name' }, { field: 'size', title: 'Size' }];
const notes = [{ code: 'p', name: 'pear', size: 10 }, { code: 'a', name: 'Apple', size: 9 }, { code: 'f', name: 'fig', size: 100 }];

// The component as a page made with React has it: drawn again with other rows, in the mode that draws everything twice.
function page(props) {
  const place = document.body.appendChild(document.createElement('div'));
  const root = createRoot(place);
  const draw = (more) => flushSync(() => root.render(h(StrictMode, null, h(DataTable, { columns, keyOf: (row) => row.code, ...props, ...more }))));
  draw();
  const lines = () => place.querySelectorAll('tbody tr');
  return {
    draw, lines,
    names: () => lines().map((line) => line.childNodes[0].textContent).join(' '),
    chosen: () => lines().filter((line) => line.getAttribute('aria-selected') === 'true').map((line) => line.childNodes[0].textContent).join(' '),
    head: (title) => place.querySelectorAll('th button').find((one) => one.textContent === title),
  };
}

test('data_table.G3 the component keeps the order and the choice when it is drawn with other rows', async () => {
  const told = [];
  const t = page({ rows: notes, onChoose: (key, row) => told.push([key, row.name]) });
  await click(t.head('Name'));
  assert.equal(t.names(), 'Apple fig pear');
  await click(t.lines()[1]);
  t.draw({ rows: [{ code: 'k', name: 'kiwi', size: 1 }, ...notes] });
  assert.equal(t.names(), 'Apple fig kiwi pear');
  assert.equal(t.chosen(), 'fig');
  assert.deepEqual(told, [['f', 'fig']]);
  t.draw({ rows: notes.slice(0, 2) });
  t.draw({ rows: notes });
  assert.equal(t.chosen(), ''); // its row was gone
});

test('data_table.G5 the component leaves the keyboard where it is when it is drawn again', async () => {
  const t = page({ rows: notes });
  t.lines()[0].focus();
  await press(document.activeElement, 'ArrowDown');
  t.draw({ rows: [...notes] });
  assert.ok(document.activeElement === t.lines()[1]);
  t.head('Size').focus();
  t.draw({ rows: notes.slice(0, 1) });
  assert.ok(document.activeElement === t.head('Size'));
  const beside = page({ rows: notes });
  beside.lines()[2].focus();
  t.draw({ rows: notes });
  assert.ok(document.activeElement === beside.lines()[2]); // another table is not disturbed
});
