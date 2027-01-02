import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { RateLimiter } from '../../rate_limiter.js';

function bench(t) {
  const folder = mkdtempSync(join(tmpdir(), 'limits-'));
  const open = [];
  t.after(() => {
    for (const limiter of open) limiter.close();
    rmSync(folder, { recursive: true });
  });
  const b = { now: 1000 };
  b.opened = () => {
    open.push(new RateLimiter(1, 3, () => b.now, join(folder, 'limits.db')));
    return open.at(-1);
  };
  return b;
}

test('rate_limiter sqlite two that have the file open keep to one rate', (t) => {
  const b = bench(t);
  const one = b.opened();
  const other = b.opened();
  assert.deepEqual([one.take('a'), other.take('a'), one.take('a'), other.take('a')], [0, 0, 0, 1]);
  assert.equal(other.take('b'), 0);
  assert.deepEqual([one.size(), other.size()], [2, 2]);
});

test('rate_limiter sqlite a restart gives no new share', (t) => {
  const b = bench(t);
  const first = b.opened();
  assert.deepEqual([1, 2, 3, 4].map(() => first.take('a')), [0, 0, 0, 1]);
  const second = b.opened();
  assert.equal(second.take('a'), 1);
  b.now = 1001;
  assert.deepEqual([second.take('a'), second.take('a')], [0, 1]);
});

test('rate_limiter sqlite a clock that was set back takes nothing away', (t) => {
  const b = bench(t);
  const limiter = b.opened();
  limiter.take('a');
  b.now = 500; // the clock of the computer may be set; the wait does not grow by that
  assert.deepEqual([1, 2, 3].map(() => limiter.take('a')), [0, 0, 1]);
});

test('rate_limiter sqlite a burst without an end cannot be written down', () => {
  assert.throws(() => new RateLimiter(1, Infinity), RangeError);
});
