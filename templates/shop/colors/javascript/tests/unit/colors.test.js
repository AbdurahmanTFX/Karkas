import test from 'node:test';
import assert from 'node:assert/strict';
import { fromBytes, fromText, toBytes, toText } from '../../colors.js';

const of = (r, g, b, a) => (a === undefined ? { r, g, b } : { r, g, b, a });

test('colors.G1 a part becomes the nearest step', () => {
  assert.deepEqual(toBytes(of(0, 0.5, 1, 1)), of(0, 128, 255, 255));
  assert.deepEqual(toBytes(of(0.4 / 255, 0.6 / 255, 200.4 / 255, 0.25)), of(0, 1, 200, 64));
  assert.deepEqual(toBytes(of(0.2, 0.4, 0.6)), of(51, 102, 153, 255)); // no opacity: full
});

test('colors.G1 what is outside becomes the nearest end', () => {
  assert.deepEqual(toBytes(of(-0.5, 1.5, 300, -1)), of(0, 255, 255, 0));
  assert.deepEqual(toBytes(of(NaN, 0, 0)), of(0, 0, 0, 255));
});

test('colors.G2 every byte comes back', () => {
  for (let n = 0; n < 256; n += 1) assert.deepEqual(toBytes(fromBytes(of(n, 255 - n, n, n))), of(n, 255 - n, n, n));
  assert.deepEqual(fromBytes(of(255, 0, 51)), of(1, 0, 0.2, 1));
});

test('colors.G3 a colour is written as the web does', () => {
  assert.equal(toText(of(255, 136, 0, 255)), '#ff8800');
  assert.equal(toText(of(1, 2, 3)), '#010203');
  assert.equal(toText(of(255, 136, 0, 254)), '#ff8800fe');
  assert.equal(toText(of(0, 0, 0, 0)), '#00000000');
});

test('colors.G3 a text is read in its long and its short form', () => {
  assert.deepEqual(fromText('#ff8800'), of(255, 136, 0, 255));
  assert.deepEqual(fromText('#FF880080'), of(255, 136, 0, 128));
  assert.deepEqual(fromText('#f80'), of(255, 136, 0, 255));
  assert.deepEqual(fromText('#f807'), of(255, 136, 0, 119));
});

test('colors.G4 a text that is no colour is an error', () => {
  for (const text of ['', '#', 'ff8800', '#ff', '#ff880', '#ff88001', '#ff8800001', '#gg8800', '#+18800', '#ff 800', 'orange']) {
    assert.throws(() => fromText(text), RangeError, text);
  }
});

test('colors.G4 a part that is no byte is an error', () => {
  for (const color of [of(256, 0, 0), of(0, -1, 0), of(0, 0, 0.5), of(0, 0, 0, 256), of(0, 0)]) assert.throws(() => toText(color), RangeError);
});
