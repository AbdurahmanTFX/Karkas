import test from 'node:test';
import assert from 'node:assert/strict';
import { Validator } from '../../validator.js';

const users = new Validator({
  name: { kind: 'text', least: 1, most: 5 },
  age: { kind: 'whole', least: 0, most: 150 },
  height: { kind: 'number', least: 0.5, most: 2.5 },
  news: { kind: 'yesNo' },
  mail: { kind: 'text', required: false, test: (text) => text.includes('@') },
});
const ann = { name: 'Ann', age: 30, height: 1.7, news: false, mail: 'a@b' };
const code = (changed) => users.check({ ...ann, ...changed })[0]?.code ?? '';

test('validator.G1 a right record passes', () => {
  assert.deepEqual(users.check(ann), []);
  assert.equal(code({ news: true }), '');
});

test('validator.G1 limits hold to the last value', () => {
  assert.deepEqual([0, -1, 150, 151].map((age) => code({ age })), ['', 'small', '', 'large']);
  assert.deepEqual([2.5, 2.51, 1].map((height) => code({ height })), ['', 'large', '']);
  assert.deepEqual(['', 'Алиса', 'Alisia', '👍👍👍👍👍'].map((name) => code({ name })), ['small', '', 'large', '']);
});

test('validator.G1 a value of another kind is refused', () => {
  assert.deepEqual(['30', 30.5, null, true].map((age) => code({ age })), ['kind', 'kind', 'kind', 'kind']);
  assert.deepEqual(['tall', NaN, undefined].map((height) => code({ height })), ['kind', 'kind', 'kind']);
  assert.deepEqual([code({ name: 5 }), code({ news: 1 })], ['kind', 'kind']);
});

test('validator.G1 a test of our own decides', () => {
  assert.equal(code({ mail: 'nowhere' }), 'form');
});

test('validator.G2 everything that is wrong is told at once', () => {
  assert.deepEqual(users.check({ name: 'Ann', age: 200, height: 'x', mail: '?' }), [
    { field: 'age', code: 'large' }, { field: 'height', code: 'kind' }, { field: 'news', code: 'missing' }, { field: 'mail', code: 'form' }]);
});

test('validator.G2 a missing field is told when it is required', () => {
  const { mail, ...withoutMail } = ann;
  const { age, ...withoutAge } = ann;
  assert.deepEqual(users.check(withoutMail), []);
  assert.deepEqual(users.check(withoutAge), [{ field: 'age', code: 'missing' }]);
});

test('validator.G3 a field nobody described is refused', () => {
  assert.deepEqual(users.check({ ...ann, admin: true, constructor: 1 }), [
    { field: 'admin', code: 'unknown' }, { field: 'constructor', code: 'unknown' }]);
});
