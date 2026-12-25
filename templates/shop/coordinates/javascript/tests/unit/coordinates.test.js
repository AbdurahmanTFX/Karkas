import test from 'node:test';
import assert from 'node:assert/strict';
import { flipY, fromShare, toShare } from '../../coordinates.js';

test('coordinates.G1 the lower border becomes the upper one', () => {
  assert.deepEqual(flipY({ x: 3, y: 0 }, 100), { x: 3, y: 100 });
  assert.deepEqual(flipY({ x: 3, y: 100 }, 100), { x: 3, y: 0 });
  assert.deepEqual(flipY({ x: -7, y: 30 }, 100), { x: -7, y: 70 });
  assert.deepEqual(flipY({ x: 0, y: 130 }, 100), { x: 0, y: -30 }); // outside stays outside
});

test('coordinates.G2 flipped twice it is where it was', () => {
  for (const place of [{ x: 0, y: 0 }, { x: 5, y: 12.5 }, { x: -1, y: 90 }]) assert.deepEqual(flipY(flipY(place, 64), 64), place);
});

test('coordinates.G3 the corners are 0 and 1 in a picture of any size', () => {
  for (const [width, height] of [[800, 600], [3, 0.5]]) {
    assert.deepEqual(toShare({ x: 0, y: 0 }, { width, height }), { x: 0, y: 0 });
    assert.deepEqual(toShare({ x: width, y: height }, { width, height }), { x: 1, y: 1 });
  }
  assert.deepEqual(toShare({ x: 200, y: 450 }, { width: 800, height: 600 }), { x: 0.25, y: 0.75 });
});

test('coordinates.G4 the place comes back', () => {
  const size = { width: 400, height: 120 };
  assert.deepEqual(fromShare(toShare({ x: 300, y: 90 }, size), size), { x: 300, y: 90 });
});

test('coordinates.G4 the same part of another picture', () => {
  assert.deepEqual(fromShare(toShare({ x: 600, y: 150 }, { width: 800, height: 600 }), { width: 160, height: 120 }), { x: 120, y: 30 });
});

test('coordinates.G5 a picture without a size is an error', () => {
  for (const [width, height] of [[0, 10], [10, 0], [-1, 10], [10, -1], [NaN, 10]]) {
    assert.throws(() => toShare({ x: 1, y: 1 }, { width, height }), RangeError);
    assert.throws(() => fromShare({ x: 1, y: 1 }, { width, height }), RangeError);
  }
});
