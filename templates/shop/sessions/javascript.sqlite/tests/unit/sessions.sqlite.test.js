import test from 'node:test';
import assert from 'node:assert/strict';
import { mkdtempSync, readFileSync, readdirSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { Sessions } from '../../sessions.js';

function bench(t) {
  const folder = mkdtempSync(join(tmpdir(), 'sessions-'));
  const open = [];
  t.after(() => {
    for (const sessions of open) sessions.db.close();
    rmSync(folder, { recursive: true });
  });
  const b = { now: 1000, folder };
  b.opened = () => {
    open.push(new Sessions(10, 100, () => b.now, undefined, join(folder, 'sessions.db')));
    return open.at(-1);
  };
  return b;
}

test('sessions sqlite a restart signs nobody out', (t) => {
  const b = bench(t);
  const ann = b.opened().open('ann');
  const bob = b.opened().open({ id: 7 });
  b.now = 1009;
  const second = b.opened();
  assert.deepEqual([second.find(ann), second.size()], ['ann', 2]);
  b.now = 1010;
  assert.deepEqual([b.opened().find(ann), b.opened().find(bob)], ['ann', undefined]); // 'ann' was used meanwhile
});

test('sessions sqlite the file does not show the tokens', (t) => {
  const b = bench(t);
  const token = b.opened().open('ann');
  const text = readdirSync(b.folder).map((name) => readFileSync(join(b.folder, name), 'latin1')).join('');
  assert.ok(text.includes('ann'));
  assert.ok(!text.includes(token));
});
