import test from 'node:test';
import assert from 'node:assert/strict';
import { FixedStep } from '../../fixed_step.js';

test('fixed_step.G1 the steps keep up with the time', () => {
  const s = new FixedStep(0.01);
  let time = 0;
  let steps = 0;
  for (let frame = 0; frame < 1000; frame += 1) {
    const elapsed = 0.001 * ((frame * 7) % 40); // 0 to 39 ms
    time += elapsed;
    steps += s.advance(elapsed);
    assert.ok(steps * 0.01 <= time + 1e-9);
    assert.ok((steps + 1) * 0.01 > time - 1e-9);
  }
  assert.ok(steps > 1900);
});

test('fixed_step.G1 short frames add up to a step', () => {
  const s = new FixedStep(0.25);
  assert.deepEqual([0.125, 0.125, 0.125, 0.125, 0.75].map((elapsed) => s.advance(elapsed)), [0, 1, 0, 1, 3]);
});

test('fixed_step.G1 a clock that goes back is no time', () => {
  const s = new FixedStep(0.25);
  assert.deepEqual([0.125, -100, 0.125].map((elapsed) => s.advance(elapsed)), [0, 0, 1]);
});

test('fixed_step.G1 a step that takes no time is refused', () => {
  for (const dt of [0, -0.25, NaN, undefined]) assert.throws(() => new FixedStep(dt), RangeError, `${dt}`);
});

test('fixed_step.G2 a limit below one step is refused', () => {
  for (const most of [0, -1, NaN]) assert.throws(() => new FixedStep(0.25, most), RangeError, `${most}`);
});

test('fixed_step.G2 a time without an end is a long halt and one that is none is no time', () => {
  const s = new FixedStep(0.25);
  assert.deepEqual([0.125, NaN, undefined, 0.125].map((elapsed) => s.advance(elapsed)), [0, 0, 0, 1]);
  assert.deepEqual([s.advance(Infinity), s.blend(), s.advance(0.25)], [5, 0, 1]);
});

test('fixed_step.G2 after a long halt no more than the limit', () => {
  const s = new FixedStep(0.25);
  assert.deepEqual([s.advance(1.25), s.advance(60), s.blend()], [5, 5, 0]);
  assert.equal(s.advance(0.25), 1); // the rest is dropped
  assert.equal(new FixedStep(0.25, 2).advance(0.75), 2);
});

test('fixed_step.G3 the blend says how much of the next step has passed', () => {
  const s = new FixedStep(0.25);
  assert.equal(s.blend(), 0);
  s.advance(0.3125);
  assert.equal(s.blend(), 0.25);
  s.advance(0.125);
  assert.equal(s.blend(), 0.75);
});
