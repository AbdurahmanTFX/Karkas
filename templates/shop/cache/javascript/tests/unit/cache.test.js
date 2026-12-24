import test from 'node:test';
import assert from 'node:assert/strict';
import { Cache } from '../../cache.js';

test('cache.G1 a value that was put comes back', () => {
  const c = new Cache(2);
  c.put('a', 1);
  assert.equal(c.get('a'), 1);
  assert.equal(c.get('b'), undefined);
});

test('cache.G1 a second put replaces the first', () => {
  const c = new Cache(2);
  c.put('b', 3);
  c.put('a', 1);
  c.put('a', 2);
  assert.equal(c.get('a'), 2);
  assert.equal(c.size(), 2);
  assert.equal(c.get('b'), 3); // nobody had to go for it
});

test('cache.G1 what was removed is gone', () => {
  const c = new Cache(2);
  c.put('a', 1);
  assert.equal(c.remove('a'), true);
  assert.equal(c.remove('a'), false);
  assert.equal(c.get('a'), undefined);
});

test('cache.G2 the entry nobody asked for the longest goes', () => {
  const c = new Cache(2);
  c.put('a', 1);
  c.put('b', 2);
  assert.equal(c.get('a'), 1);
  c.put('c', 3);
  assert.equal(c.get('b'), undefined);
  assert.deepEqual([c.get('a'), c.get('c')], [1, 3]);
});

test('cache.G2 one whose time is over goes before one that lives', () => {
  let now = 0;
  const c = new Cache(2, 10, () => now);
  c.put('old', 1);
  now = 5;
  c.put('young', 2);
  assert.equal(c.get('old'), 1); // used last, but over sooner
  now = 11;
  c.put('new', 3);
  assert.deepEqual([c.get('young'), c.get('new')], [2, 3]);
});

test('cache.G3 it is gone when its time is over', () => {
  let now = 100;
  const c = new Cache(2, 10, () => now);
  c.put('a', 1);
  now = 109.9;
  assert.equal(c.get('a'), 1);
  now = 110;
  assert.equal(c.get('a'), undefined);
  assert.equal(c.remove('a'), false); // it takes no room either
});

test('cache.G3 a put begins the time anew', () => {
  let now = 0;
  const c = new Cache(2, 10, () => now);
  c.put('a', 1);
  now = 6;
  c.put('a', 2);
  now = 12;
  assert.equal(c.get('a'), 2);
});

test('cache.G3 without a time it stays', () => {
  let now = 0;
  const c = new Cache(2, 0, () => now);
  c.put('a', 1);
  now = 1e9;
  assert.equal(c.get('a'), 1);
});

test('cache.G4 never more than the limit', () => {
  let now = 0;
  const c = new Cache(3, 10, () => now);
  for (let i = 0; i < 10; i += 1) {
    c.put(i, 'x');
    assert.equal(c.size(), Math.min(i + 1, 3));
  }
  now = 10;
  assert.equal(c.size(), 0); // those that are over do not count
  const one = new Cache(1);
  one.put('a', 1);
  one.put('b', 2);
  assert.deepEqual([one.get('a'), one.get('b')], [undefined, 2]);
});

test('cache.G4 a limit of nothing keeps nothing', () => {
  const c = new Cache(0);
  c.put('a', 1);
  assert.equal(c.get('a'), undefined);
  assert.equal(c.size(), 0);
});
