import test from 'node:test';
import assert from 'node:assert/strict';
import { SearchIndex } from '../../search_index.js';

function notes() {
  const s = new SearchIndex();
  s.add(1, 'Bread and butter');
  s.add(2, 'Butter, bread, Butter!');
  s.add(3, 'Ёжик нёс Яблоко (bread-crumbs)');
  return s;
}

test('search_index.G1 every word of the query is in what is found', () => {
  const s = notes();
  assert.deepEqual(s.find('and bread'), [1]);
  assert.deepEqual(s.find('bread and jam'), []);
  assert.deepEqual(s.find('crumbs bread'), [3]);
});

test('search_index.G1 the last word may be unfinished', () => {
  const s = notes();
  assert.deepEqual(s.find('bread cr'), [3]);
  assert.deepEqual(s.find('brea and'), []);
  assert.deepEqual(s.find('read'), []);
  s.add(4, 'breadth');
  assert.deepEqual(s.find('bread and'), [1]);
  assert.deepEqual(s.find('bread'), [1, 2, 3, 4]);
});

test('search_index.G1 case and signs around the words do not count', () => {
  const s = notes();
  assert.deepEqual(s.find(' AND... '), [1]);
  assert.deepEqual(s.find('ёЖИК, яблоко'), [3]);
  assert.deepEqual(s.find('ЁЖ'), [3]);
});

test('search_index.G1 a query without words finds nothing', () => {
  assert.deepEqual(notes().find(''), []);
  assert.deepEqual(notes().find(' ?! '), []);
});

test('search_index.G2 the text that holds the words more often comes first', () => {
  const s = notes();
  assert.deepEqual(s.find('bread butter'), [2, 1]);
  assert.deepEqual(s.find('butter'), [2, 1]);
  s.add(4, 'bread bread bread');
  assert.deepEqual(s.find('b'), [2, 4, 1, 3]);
});

test('search_index.G2 among equals the one added first', () => {
  const s = notes();
  s.add(0, 'bread');
  assert.deepEqual(s.find('bread'), [1, 2, 3, 0]);
  s.add(1, 'bread'); // added anew
  assert.deepEqual(s.find('bread'), [2, 3, 0, 1]);
});

test('search_index.G3 a text that was removed is not found', () => {
  const s = notes();
  assert.equal(s.remove(2), true);
  assert.equal(s.remove(2), false);
  assert.deepEqual(s.find('butter'), [1]);
});

test('search_index.G3 a text that was replaced is found by its new words only', () => {
  const s = notes();
  s.add(1, 'Tea');
  assert.deepEqual(s.find('and'), []);
  assert.deepEqual(s.find('tea'), [1]);
  assert.deepEqual(s.find('butter'), [2]);
});
