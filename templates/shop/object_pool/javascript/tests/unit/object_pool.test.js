import test from 'node:test';
import assert from 'node:assert/strict';
import { ObjectPool } from '../../object_pool.js';

function bench() {
  const b = { made: 0, broken: false };
  b.pool = new ObjectPool(2, () => {
    if (b.broken) throw new Error('no connection');
    b.made += 1;
    return { x: 0 };
  }, (object) => { object.x = 0; });
  return b;
}

test('object_pool.G1 what was given back is taken again', () => {
  const b = bench();
  const first = b.pool.take();
  assert.equal(b.pool.give(first), true);
  assert.equal(b.pool.take(), first);
  assert.equal(b.made, 1);
});

test('object_pool.G1 an object comes as new', () => {
  const { pool } = bench();
  const object = pool.take();
  object.x = 5;
  pool.give(object);
  assert.deepEqual(pool.take(), { x: 0 });
});

test('object_pool.G2 never more objects than the limit', () => {
  const { pool } = bench();
  const first = pool.take();
  const second = pool.take();
  assert.notEqual(first, second);
  assert.equal(pool.take(), undefined);
  assert.equal(pool.size(), 2);
  pool.give(second);
  assert.equal(pool.take(), second);
  const none = bench();
  none.broken = true;
  assert.throws(() => none.pool.take(), /no connection/);
  none.broken = false;
  assert.ok(none.pool.take()); // one that could not be made does not count
  assert.ok(none.pool.take());
});

test('object_pool.G3 an object given back twice is refused', () => {
  const { pool } = bench();
  const object = pool.take();
  assert.deepEqual([pool.give(object), pool.give(object)], [true, false]);
  assert.notEqual(pool.take(), pool.take());
});

test('object_pool.G3 an object of somebody else is refused', () => {
  const { pool } = bench();
  const mine = { x: 7 };
  pool.take();
  assert.equal(pool.give(mine), false);
  assert.equal(pool.give(undefined), false);
  assert.equal(mine.x, 7);
});
