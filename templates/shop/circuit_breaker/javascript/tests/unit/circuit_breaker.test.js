import test from 'node:test';
import assert from 'node:assert/strict';
import { CircuitBreaker } from '../../circuit_breaker.js';

function bench(failures = 0) {
  const b = { now: 100 };
  b.breaker = new CircuitBreaker(3, 10, () => b.now);
  b.fail = (times) => { for (let i = 0; i < times; i += 1) b.breaker.failure(); };
  b.fail(failures);
  return b;
}

test('circuit_breaker.G1 after enough failures in a row calls are refused', () => {
  const b = bench(2);
  assert.equal(b.breaker.allow(), true);
  b.fail(1);
  assert.equal(b.breaker.allow(), false);
  b.now += 9.9;
  assert.equal(b.breaker.allow(), false);
});

test('circuit_breaker.G1 a success in between begins the count anew', () => {
  const b = bench(2);
  b.breaker.success();
  b.fail(2);
  assert.equal(b.breaker.allow(), true);
  b.fail(1);
  assert.equal(b.breaker.allow(), false);
});

test('circuit_breaker.G2 after the pause one call tries', () => {
  const b = bench(3);
  b.now += 10;
  assert.deepEqual([b.breaker.allow(), b.breaker.allow(), b.breaker.allow()], [true, false, false]);
});

test('circuit_breaker.G2 a trial that never answered is followed by another one', () => {
  const b = bench(3);
  b.now += 10;
  assert.equal(b.breaker.allow(), true);
  b.now += 9.9;
  assert.equal(b.breaker.allow(), false);
  b.now += 0.2;
  assert.equal(b.breaker.allow(), true);
});

test('circuit_breaker.G3 a trial that works lets every call through', () => {
  const b = bench(3);
  b.now += 10;
  assert.equal(b.breaker.allow(), true);
  b.breaker.success();
  assert.deepEqual([b.breaker.allow(), b.breaker.allow()], [true, true]);
  b.fail(2); // the count is new too
  assert.equal(b.breaker.allow(), true);
});

test('circuit_breaker.G3 a trial that fails begins the pause anew', () => {
  const b = bench(3);
  b.now += 10;
  assert.equal(b.breaker.allow(), true);
  b.now += 4;
  b.breaker.failure();
  b.now += 9.9;
  assert.equal(b.breaker.allow(), false);
  b.now += 0.2;
  assert.equal(b.breaker.allow(), true);
});
