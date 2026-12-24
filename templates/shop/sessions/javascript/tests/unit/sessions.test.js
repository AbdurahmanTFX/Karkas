import test from 'node:test';
import assert from 'node:assert/strict';
import { Sessions } from '../../sessions.js';

function bench() {
  const b = { now: 0 };
  b.all = new Sessions(10, 100, () => b.now);
  return b;
}

test('sessions.G1 an open session is found by its token', () => {
  const { all } = bench();
  const ann = all.open('ann');
  const bob = all.open('bob');
  assert.deepEqual([all.find(ann), all.find(bob)], ['ann', 'bob']);
  assert.deepEqual([all.find('ann'), all.find(''), all.find(undefined)], [undefined, undefined, undefined]);
});

test('sessions.G1 a session that is used goes on', () => {
  const b = bench();
  const token = b.all.open('ann');
  for (b.now = 9; b.now < 50; b.now += 9) assert.equal(b.all.find(token), 'ann');
});

test('sessions.G2 a session nobody used ends', () => {
  const b = bench();
  const token = b.all.open('ann');
  b.now = 9.9;
  assert.equal(b.all.find(token), 'ann');
  b.now = 19.9;
  assert.equal(b.all.find(token), undefined);
  b.now = 0;
  assert.equal(b.all.find(token), undefined); // it does not come back
});

test('sessions.G2 a session ends after its longest time though it is used', () => {
  const b = bench();
  const token = b.all.open('ann');
  for (b.now = 9; b.now < 100; b.now += 9) assert.equal(b.all.find(token), 'ann');
  b.now = 100;
  assert.equal(b.all.find(token), undefined);
});

test('sessions.G2 sessions that ended do not stay in memory', () => {
  const b = bench();
  for (let i = 0; i < 5; i += 1) b.all.open('ann');
  assert.equal(b.all.size(), 5);
  b.now = 10;
  b.all.open('bob');
  assert.equal(b.all.size(), 1);
});

test('sessions.G3 a token is long and random', () => {
  const { all } = bench();
  const token = all.open('ann');
  assert.match(token, /^[0-9a-f]{64}$/); // 32 bytes
  assert.notEqual(token, all.open('ann'));
});

test('sessions.G3 a token that is taken is drawn again', () => {
  const drawn = ['c', 'a', 'a'];
  const all = new Sessions(10, 100, () => 0, () => drawn.pop());
  assert.equal(all.open('ann'), 'a');
  assert.equal(all.open('bob'), 'c');
  assert.equal(all.find('a'), 'ann');
});

test('sessions.G4 a closed session is gone', () => {
  const { all } = bench();
  const token = all.open('ann');
  const other = all.open('ann');
  assert.equal(all.close(token), true);
  assert.equal(all.close(token), false);
  assert.equal(all.find(token), undefined);
  assert.equal(all.find(other), 'ann');
});

test('sessions.G4 every session of a user is closed at once', () => {
  const { all } = bench();
  const phone = all.open('ann');
  const desk = all.open('ann');
  const bob = all.open('bob');
  assert.equal(all.closeAll('ann'), 2);
  assert.deepEqual([phone, desk, bob].map((token) => all.find(token)), [undefined, undefined, 'bob']);
});
