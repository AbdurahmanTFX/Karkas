import test from 'node:test';
import assert from 'node:assert/strict';
import { page } from '../../pager.js';

const pages = (ids, after, size = 3) => page([...ids].map((id) => ({ id })), (item) => item.id, after, size);
const idsOf = (p) => p.items.map((item) => item.id).join('');

test('pager.G1 page after page brings every item once', () => {
  const got = [];
  let after;
  do {
    const p = pages('abcdefg', after);
    got.push(idsOf(p));
    after = p.next;
  } while (after !== undefined);
  assert.deepEqual(got, ['abc', 'def', 'g']);
});

test('pager.G1 the last page says that it is the last', () => {
  assert.equal(pages('abcd').next, 'c');
  assert.equal(pages('abc').next, undefined);
  assert.deepEqual(pages(''), { items: [], next: undefined });
  assert.deepEqual(pages('abc', 'c'), { items: [], next: undefined });
});

test('pager.G2 an item that comes or goes earlier moves nothing', () => {
  const first = pages('bcdefg');
  assert.equal(idsOf(first), 'bcd');
  assert.equal(idsOf(pages('abcdefg', first.next)), 'efg');
  assert.equal(idsOf(pages('defg', first.next)), 'efg');
});

test('pager.G2 the item a page ended with may be gone', () => {
  assert.equal(idsOf(pages('abcefg', 'd')), 'efg');
});

test('pager.G3 a page never holds more than the limit', () => {
  const many = Array.from({ length: 300 }, (_, i) => i);
  const sizes = [100000, 100, 99, 0, -5, undefined].map((size) => page(many, (n) => n, undefined, size).items.length);
  assert.deepEqual(sizes, [100, 100, 99, 1, 1, 20]);
});
