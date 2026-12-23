import test from 'node:test';
import assert from 'node:assert/strict';
import { retry } from '../../retry.js';

// Fails `failures` times, then works; writes down the waits.
async function bench(failures, options = {}) {
  const seen = { calls: 0, waits: [], answer: undefined, error: undefined };
  const call = async () => {
    seen.calls += 1;
    if (seen.calls <= failures) throw new Error(`error ${seen.calls}`);
    return 'answer';
  };
  try {
    seen.answer = await retry(call, { sleep: async (s) => seen.waits.push(s), chance: () => 1, ...options });
  } catch (error) {
    seen.error = error.message;
  }
  return seen;
}

test('retry.G1 a call that fails is made again until it works', async () => {
  const seen = await bench(2);
  assert.equal(seen.answer, 'answer');
  assert.equal(seen.calls, 3);
  assert.equal(seen.waits.length, 2);
});

test('retry.G1 never more often than the attempts allow', async () => {
  for (const attempts of [0, 1, 4]) {
    const seen = await bench(100, { attempts });
    assert.equal(seen.answer, undefined);
    assert.equal(seen.calls, Math.max(attempts, 1)); // it is made once in any case
    assert.equal(seen.waits.length, seen.calls - 1);
  }
  assert.equal((await bench(100)).calls, 5); // when nobody says how often
});

test('retry.G2 the waits double up to the longest one', async () => {
  const seen = await bench(100, { attempts: 6, first: 1, longest: 5 });
  assert.deepEqual(seen.waits, [1, 2, 4, 5, 5]);
  const { waits } = await bench(100, { attempts: 9 }); // when nobody says how long
  assert.deepEqual([waits.at(0), waits.at(-1)], [0.1, 10]);
});

test('retry.G2 a random part keeps callers apart', async () => {
  const seen = await bench(100, { attempts: 3, first: 1, chance: () => 0 });
  assert.deepEqual(seen.waits, [0.5, 1]); // half of the wait at least
});

test('retry.G3 the last error comes back when every attempt failed', async () => {
  assert.equal((await bench(100, { attempts: 3 })).error, 'error 3');
});

test('retry.G4 a final error is not tried again', async () => {
  const seen = await bench(100, { final: (error) => error.message === 'error 1' });
  assert.equal(seen.error, 'error 1');
  assert.deepEqual([seen.calls, seen.waits], [1, []]);
});
