import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { JobQueue } from '../../job_queue.js';

function bench(t) {
  const folder = mkdtempSync(join(tmpdir(), 'jobs-'));
  const open = [];
  t.after(() => {
    for (const queue of open) queue.close();
    rmSync(folder, { recursive: true });
  });
  const b = { now: 1000 };
  b.opened = () => {
    open.push(new JobQueue(2, 10, () => b.now, join(folder, 'jobs.db')));
    return open.at(-1);
  };
  return b;
}

test('job_queue sqlite a restart loses no job', (t) => {
  const b = bench(t);
  const first = b.opened();
  first.add({ mail: 'ann' });
  const id = first.add('urgent', 5);
  first.add('bad', 9);
  for (let i = 0; i < 2; i += 1) first.failed(first.take());
  assert.equal(first.take().job, 'urgent'); // its worker ends with the program
  const second = b.opened();
  assert.deepEqual([second.size(), second.dead()], [2, ['bad']]);
  assert.deepEqual(second.take().job, { mail: 'ann' });
  assert.equal(second.take(), undefined); // nobody else gets 'urgent' before its time is over
  b.now = 1010;
  assert.deepEqual(second.take(), { id, attempt: 2, job: 'urgent' });
});

test('job_queue sqlite two that have the file open share the work', (t) => {
  const b = bench(t);
  const one = b.opened();
  const other = b.opened();
  one.add('a');
  one.add('b');
  const first = one.take();
  assert.deepEqual([first.job, other.take().job], ['a', 'b']);
  assert.equal(other.done(first), true);
  assert.equal(one.done(first), false);
  assert.deepEqual([one.size(), other.size()], [1, 1]);
});
