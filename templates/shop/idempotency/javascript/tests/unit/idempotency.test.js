import test from 'node:test';
import assert from 'node:assert/strict';
import { Conflict, Idempotency } from '../../idempotency.js';

function bench() {
  const b = { now: 0, runs: 0, works: true };
  b.once = new Idempotency(10, () => b.now);
  b.pay = (key, request = 'pay 5') => b.once.run(key, request, async () => {
    b.runs += 1;
    if (!b.works) throw new Error('no connection');
    return `receipt ${b.runs}`;
  });
  return b;
}

test('idempotency.G1 a request that comes again gets the first answer', async () => {
  const b = bench();
  assert.equal(await b.pay('k1'), 'receipt 1');
  assert.equal(await b.pay('k1'), 'receipt 1');
  assert.deepEqual(await Promise.all([b.pay('k2'), b.pay('k2')]), ['receipt 2', 'receipt 2']); // both at once
  assert.equal(b.runs, 2);
});

test('idempotency.G1 each key has an answer of its own', async () => {
  const b = bench();
  assert.deepEqual([await b.pay('k1'), await b.pay('k2'), await b.pay('k1')], ['receipt 1', 'receipt 2', 'receipt 1']);
  assert.equal(b.once.size(), 2);
});

test('idempotency.G2 a request that failed may come again', async () => {
  const b = bench();
  b.works = false;
  await assert.rejects(b.pay('k1'), /no connection/);
  b.works = true;
  assert.equal(await b.pay('k1'), 'receipt 2');
});

test('idempotency.G3 the same key with another request is refused', async () => {
  const b = bench();
  await b.pay('k1');
  await assert.rejects(b.pay('k1', 'pay 500'), Conflict);
  assert.equal(b.runs, 1);
  assert.equal(await b.pay('k1'), 'receipt 1');
});

test('idempotency.G4 an answer is forgotten when its time is over', async () => {
  const b = bench();
  b.now = 5;
  await b.pay('k1');
  b.now = 14.9;
  assert.equal(await b.pay('k1'), 'receipt 1');
  b.now = 15;
  assert.equal(await b.pay('k1'), 'receipt 2');
});

test('idempotency.G4 what nobody asks for again does not stay', async () => {
  const b = bench();
  for (let i = 0; i < 20; i += 1) await b.pay(`k${i}`);
  assert.equal(b.once.size(), 20);
  b.now = 10;
  assert.equal(b.once.size(), 0);
});
