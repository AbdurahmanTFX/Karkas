import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { Cache } from '../../cache.js';

function bench(t) {
  const folder = mkdtempSync(join(tmpdir(), 'cache-'));
  const open = [];
  t.after(() => {
    for (const cache of open) cache.close();
    rmSync(folder, { recursive: true });
  });
  const b = { now: 1000 };
  b.opened = (limit = 2, ttl = 10) => {
    open.push(new Cache(limit, ttl, () => b.now, join(folder, 'cache.db')));
    return open.at(-1);
  };
  return b;
}

test('cache sqlite the entries are there after a restart', (t) => {
  const b = bench(t);
  const first = b.opened();
  first.put('a', { rows: [1, 2] });
  first.put('b', 2);
  assert.deepEqual(first.get('a'), { rows: [1, 2] });
  b.now = 1009;
  const second = b.opened();
  second.put('c', 3); // 'b' was not asked for the longest, before the restart too
  assert.deepEqual([second.get('a'), second.get('b'), second.get('c')], [{ rows: [1, 2] }, undefined, 3]);
  b.now = 1010;
  assert.deepEqual([second.get('a'), second.size()], [undefined, 1]);
});

test('cache sqlite two that have the file open share it', (t) => {
  const b = bench(t);
  const one = b.opened();
  const other = b.opened();
  one.put('a', 1);
  assert.equal(other.get('a'), 1);
  assert.equal(other.remove('a'), true);
  assert.equal(one.get('a'), undefined);
});

test('cache sqlite a lower limit holds from the next entry on', (t) => {
  const b = bench(t);
  const many = b.opened(5);
  for (let i = 0; i < 5; i += 1) many.put(i, i);
  const few = b.opened(2);
  few.put('new', 1);
  assert.deepEqual([few.size(), few.get(4), few.get(3)], [2, 4, undefined]);
});
