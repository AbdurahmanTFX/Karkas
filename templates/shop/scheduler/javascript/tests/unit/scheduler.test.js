import test from 'node:test';
import assert from 'node:assert/strict';
import { Scheduler } from '../../scheduler.js';

function bench() {
  const b = { now: 0, calls: [] };
  b.s = new Scheduler(() => b.now);
  b.say = (name) => () => b.calls.push(name);
  b.run = (time) => {
    b.now = time;
    return b.s.run();
  };
  return b;
}

test('scheduler.G1 what is due is called and the earliest first', () => {
  const { s, say, run, calls } = bench();
  s.at(5, say('five'));
  s.at(2, say('two'));
  s.at(9, say('nine'));
  run(1.9);
  assert.deepEqual(calls, []);
  run(5);
  run(6);
  assert.deepEqual(calls, ['two', 'five']);
});

test('scheduler.G1 a repeated call comes at every period', () => {
  const b = bench();
  b.now = 1;
  b.s.every(10, b.say('tick'));
  for (const time of [10.9, 11, 20.9, 21, 31]) {
    b.run(time);
    b.calls.push('|');
  }
  assert.deepEqual(b.calls, ['|', 'tick', '|', '|', 'tick', '|', 'tick', '|']);
});

test('scheduler.G1 a call that is added by a call waits for the next look', () => {
  const { s, say, run, calls } = bench();
  s.at(1, () => s.at(0, say('added')));
  assert.equal(run(1), 0);
  assert.deepEqual(calls, []);
  assert.equal(run(1), undefined);
  assert.deepEqual(calls, ['added']);
});

test('scheduler.G1 a call that fails loses none of the others', () => {
  const { s, say, run, calls } = bench();
  s.at(1, () => { throw new Error('broken'); });
  s.at(2, say('behind'));
  assert.throws(() => run(3), /broken/);
  run(3);
  assert.deepEqual(calls, ['behind']);
});

test('scheduler.G2 after a long sleep a repeated call happens once and keeps its beat', () => {
  const { s, say, run, calls } = bench();
  s.every(10, say('tick'));
  assert.equal(run(47), 3);
  assert.deepEqual(calls, ['tick']);
  assert.equal(run(50), 10);
  assert.deepEqual(calls, ['tick', 'tick']);
});

test('scheduler.G3 what was cancelled is not called', () => {
  const { s, say, run, calls } = bench();
  const once = s.at(1, say('once'));
  const often = s.every(1, say('often'));
  assert.notEqual(once, often);
  s.at(3, say('stays'));
  assert.equal(s.cancel(once), true);
  assert.equal(s.cancel(often), true);
  assert.equal(s.cancel(often), false);
  run(3);
  assert.deepEqual(calls, ['stays']);
});

test('scheduler.G3 a call cancels another one that is due as well', () => {
  const { s, say, run, calls } = bench();
  let later = 0;
  const own = s.every(1, () => {
    calls.push('first');
    s.cancel(own);
    s.cancel(later);
  });
  later = s.at(2, say('later'));
  run(2);
  run(9);
  assert.deepEqual(calls, ['first']);
});

test('scheduler.G4 the wait until the next call', () => {
  const { s, say, run } = bench();
  assert.equal(run(0), undefined);
  s.at(8, say('a'));
  s.at(5, say('b'));
  assert.equal(run(1), 4);
  assert.equal(run(6), 2);
  assert.equal(run(8), undefined);
});
