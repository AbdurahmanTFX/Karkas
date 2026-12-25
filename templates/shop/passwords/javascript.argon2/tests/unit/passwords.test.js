import test from 'node:test';
import assert from 'node:assert/strict';
import { check, make, outdated } from '../../passwords.js';

const QUICK = 4; // little work, for tests only

test('passwords.G1 the right password passes and no other one', async () => {
  assert.equal(await check('correct horse', await make('correct horse')), true);
  const stored = await make('correct horse', QUICK);
  assert.equal(await check('correct horse', stored), true);
  for (const wrong of ['correct hors', 'correct horse ', 'Correct horse', '']) assert.equal(await check(wrong, stored), false);
  // what other programs make: this one is of argon2-cffi in Python
  assert.equal(await check('correct horse', '$argon2id$v=19$m=16,t=3,p=1$c29tZXNhbHRzb21lc2FsdA$s7UslALtJs+hqt4aWqPHR6NNNc+1wZ8IxQ7H1dBfy18'), true);
});

test('passwords.G1 the same letters typed in another way pass', async () => {
  assert.equal(await check('cafe\u0301 \u0438\u0306', await make('caf\u00e9 \u0439', QUICK)), true);
});

test('passwords.G2 the stored text is never the same twice', async () => {
  assert.notEqual(await make('secret', QUICK), await make('secret', QUICK));
});

test('passwords.G2 the stored text does not show the password', async () => {
  const stored = await make('secret', QUICK);
  assert.match(stored, /^\$argon2id\$v=19\$m=16,t=3,p=1\$[A-Za-z0-9+/]{22}\$[A-Za-z0-9+/]{43}$/);
  assert.match(await make('secret'), /^\$argon2id\$v=19\$m=65536,t=3,p=1\$/);
  assert.equal(stored.includes('secret'), false);
});

test('passwords.G3 a damaged text lets nobody in', async () => {
  const good = await make('secret', QUICK);
  const [, scheme, , cost, salt, hash] = good.split('$');
  const costs = ['m=16,t=3', 'm=4194304,t=3,p=1', 'm=16,t=0,p=1', 'm=16,t=90,p=1', 'm=16,t=3,p=0', 'm=16,t=3,p=3', 'm=512,t=3,p=60'];
  for (const bad of ['', undefined, 'secret', good.slice(0, -1), `${good}0`, ...costs.map((c) => good.replace(cost, c)),
    good.replace(scheme, 'argon2i'), good.replace(scheme, 'md5'), good.replace(hash, ''), good.replace(salt, hash.slice(0, 22))]) {
    assert.equal(await check('secret', bad), false, String(bad));
  }
});

test('passwords.G4 a text made with less work is told', async () => {
  const stored = await make('secret', QUICK);
  assert.equal(outdated(stored), true);
  assert.equal(outdated(stored, QUICK + 1), true);
  assert.equal(outdated(stored, QUICK), false);
  assert.equal(outdated(stored.replace('t=3', 't=2'), QUICK), true);
  assert.equal(outdated('plain text'), true);
});
