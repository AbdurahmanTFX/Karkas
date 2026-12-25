import test from 'node:test';
import assert from 'node:assert/strict';
import { History } from '../../undo.js';

function typed(letters, limit) {
  const h = new History('', limit);
  for (let n = 1; n <= letters.length; n += 1) h.push(letters.slice(0, n));
  return h;
}

test('undo.G1 undo brings back each state in turn', () => {
  const h = typed('abc');
  assert.deepEqual([h.state(), h.undo(), h.undo(), h.state()], ['abc', 'ab', 'a', 'a']);
});

test('undo.G1 redo goes the way forth', () => {
  const h = typed('abc');
  h.undo();
  h.undo();
  assert.deepEqual([h.redo(), h.redo(), h.state()], ['ab', 'abc', 'abc']);
});

test('undo.G1 at the end nothing happens', () => {
  const h = typed('a');
  assert.deepEqual([h.redo(), h.state()], [undefined, 'a']);
  assert.deepEqual([h.undo(), h.undo(), h.state(), h.redo()], ['', undefined, '', 'a']);
});

test('undo.G2 a new state drops what was undone', () => {
  const h = typed('abc');
  h.undo();
  h.undo();
  h.push('ax');
  assert.deepEqual([h.redo(), h.state(), h.undo(), h.redo()], [undefined, 'ax', 'a', 'ax']);
});

test('undo.G3 the oldest step goes when there are too many', () => {
  const h = typed('abcd', 2);
  assert.deepEqual([h.undo(), h.undo(), h.undo()], ['abc', 'ab', undefined]);
  const usual = typed('x'.repeat(150));
  let steps = 0;
  while (usual.undo() !== undefined) steps += 1;
  assert.equal(steps, 100);
});
