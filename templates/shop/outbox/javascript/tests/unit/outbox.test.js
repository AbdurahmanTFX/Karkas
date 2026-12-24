import test from 'node:test';
import assert from 'node:assert/strict';
import { Outbox } from '../../outbox.js';

function bench() {
  const b = { disk: [], full: false, got: [] };
  b.open = () => new Outbox((messages) => {
    if (b.full) throw new Error('disk full');
    b.disk = messages;
  }, b.disk);
  b.take = async (id, message) => {
    b.got.push(message);
    return true;
  };
  return b;
}

test('outbox.G1 messages arrive in the order they were added', async () => {
  const b = bench();
  const box = b.open();
  assert.deepEqual(['a', 'b', 'c'].map((text) => box.add(text)), [1, 2, 3]);
  assert.equal(box.waiting(), 3);
  assert.equal(await box.send(b.take), 3);
  assert.deepEqual(b.got, ['a', 'b', 'c']);
});

test('outbox.G1 a message that was taken is not sent again', async () => {
  const b = bench();
  const box = b.open();
  box.add('a');
  assert.deepEqual(await Promise.all([box.send(b.take), box.send(b.take)]), [1, 1]); // two at once
  assert.equal(box.waiting(), 0);
  assert.equal(await box.send(b.take), 0);
  assert.deepEqual([b.disk, b.got], [[], ['a']]);
});

test('outbox.G2 a message that is not taken stays first and is tried again', async () => {
  const b = bench();
  const box = b.open();
  box.add('a');
  box.add('b');
  assert.equal(await box.send(() => false), 0);
  assert.equal(box.waiting(), 2);
  assert.equal(await box.send(b.take), 2);
  assert.deepEqual(b.got, ['a', 'b']);
});

test('outbox.G2 an error of the receiver loses nothing', async () => {
  const b = bench();
  const box = b.open();
  box.add('a');
  await assert.rejects(box.send(async () => {
    box.add('b');
    throw new Error('no network');
  }), /no network/);
  assert.equal(await box.send(b.take), 2);
  assert.deepEqual(b.got, ['a', 'b']);
});

test('outbox.G3 what was not delivered is there after a restart', async () => {
  const b = bench();
  const first = b.open();
  first.add('a');
  first.add('b');
  await first.send((id) => id === 1);
  const box = b.open();
  assert.equal(box.waiting(), 1);
  assert.equal(box.add('c'), 3); // no number twice
  assert.deepEqual(b.disk, [{ id: 2, message: 'b' }, { id: 3, message: 'c' }]);
  await box.send(b.take);
  assert.deepEqual(b.got, ['b', 'c']);
});

test('outbox.G3 a message that could not be stored is not added', async () => {
  const b = bench();
  const box = b.open();
  b.full = true;
  assert.throws(() => box.add('a'), /disk full/);
  assert.equal(box.waiting(), 0);
  b.full = false;
  assert.equal(box.add('b'), 1);
  await box.send(b.take);
  assert.deepEqual(b.got, ['b']);
});
