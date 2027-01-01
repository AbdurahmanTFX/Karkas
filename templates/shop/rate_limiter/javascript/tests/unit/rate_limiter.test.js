import test from 'node:test';
import assert from 'node:assert/strict';
import { RateLimiter } from '../../rate_limiter.js';

function bench(rate, burst) {
  const b = { now: 50 };
  b.limiter = new RateLimiter(rate, burst, () => b.now);
  b.passed = (requests, key = 'a') => {
    let n = 0;
    for (let i = 0; i < requests; i += 1) n += b.limiter.take(key) === 0 ? 1 : 0;
    return n;
  };
  return b;
}
const near = (a, b) => assert.ok(Math.abs(a - b) < 1e-6, `${a} is not ${b}`);

test('rate_limiter.G1 a burst passes and the next one is refused', () => {
  const b = bench(2, 3);
  assert.equal(b.passed(3), 3);
  assert.ok(b.limiter.take('a') > 0);
});

test('rate_limiter.G1 over a long time no more than the rate', () => {
  const b = bench(2, 3);
  let passed = 0;
  for (let i = 0; i < 1000; i += 1, b.now += 0.1) passed += b.passed(1); // ten a second for 100 seconds
  assert.ok(passed >= 200 && passed <= 203, String(passed));
});

test('rate_limiter.G1 each key has its own share', () => {
  const b = bench(1, 2);
  assert.equal(b.passed(5, 'a'), 2);
  assert.equal(b.passed(5, 'b'), 2);
});

test('rate_limiter.G1 a rest gives back no more than the burst', () => {
  const b = bench(1, 2);
  assert.equal(b.passed(5), 2);
  b.now += 1;
  assert.equal(b.passed(5), 1);
  b.now += 1000;
  assert.equal(b.passed(5), 2);
});

test('rate_limiter.G2 after the wait the next one passes', () => {
  const b = bench(3, 1);
  assert.equal(b.passed(1), 1);
  b.now += 0.1;
  const wait = b.limiter.take('a');
  near(wait, 1 / 3 - 0.1);
  b.now += wait * 0.9;
  assert.equal(b.passed(1), 0);
  b.now += wait * 0.1;
  assert.equal(b.passed(1), 1);
});

test('rate_limiter.G2 a refused request costs nothing', () => {
  const b = bench(1, 1);
  assert.equal(b.passed(1), 1);
  assert.equal(b.passed(100), 0);
  near(b.limiter.take('a'), 1);
  b.now += 1;
  assert.equal(b.passed(1), 1);
});

test('rate_limiter.G2 settings that let nobody pass are refused', () => {
  for (const [rate, burst] of [[0, 3], [-1, 3], [NaN, 3], [2, 0.5], [2, 0], [2, NaN], [2, undefined]]) {
    assert.throws(() => bench(rate, burst), RangeError, `${rate}, ${burst}`);
  }
  assert.equal(bench(0.01, 1).passed(2), 1);
  assert.equal(bench(1 / 49, (1 / 49) * 49).passed(2), 1); // a hair below 1 is 1
});

test('rate_limiter.G1 a rate without an end lets everybody pass', () => {
  const b = bench(Infinity, 5);
  assert.deepEqual([b.passed(20), b.limiter.take('a')], [20, 0]);
});

test('rate_limiter.G3 a key that has rested is forgotten', () => {
  const b = bench(2, 4);
  for (let i = 0; i < 50; i += 1) b.limiter.take(`stranger ${i}`);
  b.now += 0.25;
  b.passed(4, 'busy');
  assert.equal(b.limiter.size(), 51);
  b.now += 1.75; // the strangers have rested, the busy one has not
  b.limiter.take('a');
  assert.equal(b.limiter.size(), 2);
  assert.equal(b.passed(5, 'busy'), 3);
  b.now += 2; // both have
  b.limiter.take('b');
  assert.equal(b.limiter.size(), 1);
});
