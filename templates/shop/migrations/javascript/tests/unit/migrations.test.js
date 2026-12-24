import test from 'node:test';
import assert from 'node:assert/strict';
import { Migrations } from '../../migrations.js';

function bench() {
  const b = { saved: [], broken: false };
  b.all = new Migrations([
    (data) => [...data, 'a'],
    async (data) => {
      data.push('b');
      if (b.broken) throw new Error('no name');
      return data;
    },
    (data) => [...data, 'c'],
  ]);
  b.run = (version, data) => b.all.run(version, data, async (v, d) => b.saved.push([v, d.join('')]));
  return b;
}

test('migrations.G1 every step from the version of the data on runs once', async () => {
  const { run } = bench();
  assert.deepEqual(await run(0, []), ['a', 'b', 'c']);
  assert.deepEqual(await run(1, ['x']), ['x', 'b', 'c']);
});

test('migrations.G1 data of today is left alone', async () => {
  const { run, saved, all } = bench();
  assert.deepEqual(await run(3, ['x']), ['x']);
  assert.deepEqual(saved, []);
  assert.equal(all.today(), 3);
});

test('migrations.G1 every version on the way is saved', async () => {
  const { run, saved } = bench();
  await run(0, []);
  assert.deepEqual(saved, [[1, 'a'], [2, 'ab'], [3, 'abc']]);
});

test('migrations.G2 a step that fails leaves the last good version', async () => {
  const b = bench();
  b.broken = true;
  await assert.rejects(b.run(0, []), /no name/);
  assert.deepEqual(b.saved, [[1, 'a']]);
  const mine = ['x'];
  await assert.rejects(b.run(1, mine), /no name/);
  assert.deepEqual(mine, ['x']); // not half changed
  b.broken = false;
  assert.deepEqual(await b.run(1, ['a']), ['a', 'b', 'c']);
});

test('migrations.G3 data of a newer program is refused', async () => {
  const { run, saved } = bench();
  for (const version of [4, -1, undefined]) await assert.rejects(run(version, ['x']), RangeError);
  assert.deepEqual(saved, []);
});
