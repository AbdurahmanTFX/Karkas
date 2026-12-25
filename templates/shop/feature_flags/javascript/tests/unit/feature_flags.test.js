import test from 'node:test';
import assert from 'node:assert/strict';
import { FeatureFlags } from '../../feature_flags.js';

const users = Array.from({ length: 2000 }, (_, i) => `user${i}`);
const inside = (flags, flag) => users.filter((user) => flags.enabled(flag, user));

test('feature_flags.G1 nothing at 0 and all at 1', () => {
  const flags = new FeatureFlags();
  flags.set('a', 0);
  assert.equal(inside(flags, 'a').length, 0);
  flags.set('a', 1);
  assert.equal(inside(flags, 'a').length, 2000);
  assert.equal(flags.enabled('a'), true);
});

test('feature_flags.G1 a share of the users is about that share', () => {
  const flags = new FeatureFlags();
  for (const share of [0.1, 0.5, 0.9]) {
    flags.set('a', share);
    assert.ok(Math.abs(inside(flags, 'a').length - 2000 * share) < 80);
  }
});

test('feature_flags.G1 two flags choose different users', () => {
  const flags = new FeatureFlags();
  flags.set('a', 0.5);
  flags.set('b', 0.5);
  const both = inside(flags, 'a').filter((user) => flags.enabled('b', user)).length;
  assert.ok(both > 400 && both < 600);
});

test('feature_flags.G2 a user gets the same answer in every process', () => {
  const flags = new FeatureFlags();
  flags.set('new_editor', 0.3);
  const answers = ['ann', 'bob', 'cyd', 'dan', 'eve', 'Анна'].map((user) => (flags.enabled('new_editor', user) ? 'x' : '-'));
  assert.equal(answers.join(''), 'x--x--');
  const place = 0x1125ed6f / 2 ** 32; // of ann: a share that ends there leaves them out
  flags.set('new_editor', place);
  assert.equal(flags.enabled('new_editor', 'ann'), false);
  flags.set('new_editor', place + 1 / 2 ** 32);
  assert.equal(flags.enabled('new_editor', 'ann'), true);
});

test('feature_flags.G2 who is in stays in when the share grows', () => {
  const flags = new FeatureFlags();
  let before = [];
  for (const share of [0.1, 0.2, 0.6, 0.95]) {
    flags.set('a', share);
    const now = inside(flags, 'a');
    assert.ok(now.length > before.length);
    assert.ok(before.every((user) => now.includes(user)));
    before = now;
  }
});

test('feature_flags.G3 a flag nobody set is off', () => {
  const flags = new FeatureFlags();
  assert.equal(inside(flags, 'a').length, 0);
  flags.set('ab', 1);
  assert.equal(inside(flags, 'a').length, 0);
  flags.set('a', 1);
  assert.equal(inside(flags, 'a').length, 2000);
});
