import test from 'node:test';
import assert from 'node:assert/strict';
import { JobQueue } from '../../job_queue.js';

function bench() {
  const b = { now: 0 };
  b.queue = new JobQueue(2, 10, () => b.now);
  b.next = (count) => Array.from({ length: count }, () => b.queue.take()?.job);
  return b;
}

test('job_queue.G1 the urgent first, among equals the older one', () => {
  const { queue, next } = bench();
  queue.add('a');
  queue.add('b');
  queue.add('fire', 5);
  queue.add('some day', -1);
  assert.deepEqual(next(5), ['fire', 'a', 'b', 'some day', undefined]);
});

test('job_queue.G2 a taken job is given to nobody else', () => {
  const b = bench();
  const id = b.queue.add('a');
  assert.deepEqual(b.queue.take(), { id, attempt: 1, job: 'a' });
  b.now = 9.9;
  assert.equal(b.queue.take(), undefined);
  assert.equal(b.queue.size(), 1);
});

test('job_queue.G2 a job that is done is gone', () => {
  const b = bench();
  b.queue.add('a');
  b.queue.add('b');
  const t = b.queue.take();
  const other = b.queue.take();
  assert.equal(b.queue.done(t), true);
  assert.equal(b.queue.done(t), false);
  assert.equal(b.queue.failed(t), false);
  assert.equal(b.queue.size(), 1);
  assert.equal(b.queue.done(other), true); // another job, not touched by that
  b.now = 100;
  assert.equal(b.queue.take(), undefined);
  assert.deepEqual([b.queue.size(), b.queue.dead()], [0, []]);
});

test('job_queue.G3 a job whose worker is silent is given again', () => {
  const b = bench();
  const id = b.queue.add('a');
  b.queue.take();
  b.now = 10;
  assert.deepEqual(b.queue.take(), { id, attempt: 2, job: 'a' });
});

test('job_queue.G3 the answer of a worker that came too late counts for nothing', () => {
  const b = bench();
  b.queue.add('a');
  const slow = b.queue.take();
  b.now = 10;
  const quick = b.queue.take();
  assert.equal(b.queue.done(slow), false);
  assert.equal(b.queue.failed(slow), false);
  assert.equal(b.queue.size(), 1);
  assert.equal(b.queue.done(quick), true);
});

test('job_queue.G4 a failed job comes again behind its equals', () => {
  const { queue, next } = bench();
  queue.add('a');
  queue.add('b');
  queue.add('later', -1);
  const t = queue.take();
  assert.equal(queue.failed(t), true);
  assert.equal(queue.done(t), false); // it waits again, nobody has it
  assert.deepEqual(next(3), ['b', 'a', 'later']);
});

test('job_queue.G5 a job that always fails is kept aside', () => {
  const { queue } = bench();
  queue.add('bad');
  for (let i = 0; i < 2; i += 1) {
    assert.deepEqual(queue.dead(), []);
    queue.failed(queue.take());
  }
  assert.equal(queue.take(), undefined);
  assert.deepEqual([queue.dead(), queue.size()], [['bad'], 0]);
});

test('job_queue.G5 a job whose workers always vanish is kept aside too', () => {
  const b = bench();
  b.queue.add('crashes the worker');
  b.queue.take();
  b.now = 10;
  b.queue.take();
  b.now = 20;
  assert.equal(b.queue.take(), undefined);
  assert.deepEqual(b.queue.dead(), ['crashes the worker']);
});
