import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { Conflict, Idempotency, Running } from '../../idempotency.js';

function bench(t) {
  const folder = mkdtempSync(join(tmpdir(), 'answers-'));
  const open = [];
  t.after(() => {
    for (const once of open) once.close();
    rmSync(folder, { recursive: true });
  });
  const b = { now: 1000 };
  b.opened = () => {
    open.push(new Idempotency(10, () => b.now, join(folder, 'answers.db')));
    return open.at(-1);
  };
  return b;
}
const never = () => assert.fail('it was run twice');

test('idempotency sqlite the first answer comes after a restart too', async (t) => {
  const b = bench(t);
  assert.deepEqual(await b.opened().run('k1', 'pay 5', () => ({ receipt: 1 })), { receipt: 1 });
  const second = b.opened();
  assert.deepEqual(await second.run('k1', 'pay 5', never), { receipt: 1 });
  await assert.rejects(second.run('k1', 'pay 500', never), Conflict);
  b.now = 1010;
  assert.equal(await second.run('k1', 'pay 5', () => 'again'), 'again');
});

test('idempotency sqlite a request that still runs in another process is not run twice', async (t) => {
  const b = bench(t);
  const one = b.opened();
  const other = b.opened();
  const answer = await one.run('k1', 'pay 5', async () => {
    await assert.rejects(other.run('k1', 'pay 5', never), Running);
    return 'receipt';
  });
  assert.equal(answer, 'receipt');
  assert.equal(await other.run('k1', 'pay 5', never), 'receipt');
});
