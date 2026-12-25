import test from 'node:test';
import assert from 'node:assert/strict';
import { check, make, outdated } from '../../passwords.js';

const QUICK = 4; // little work, for tests only

test('passwords.G1 the right password passes and no other one', async () => {
  assert.equal(await check('correct horse', await make('correct horse')), true);
  const stored = await make('correct horse', QUICK);
  assert.equal(await check('correct horse', stored), true);
  for (const wrong of ['correct hors', 'correct horse ', 'Correct horse', '']) assert.equal(await check(wrong, stored), false);
});

test('passwords.G1 the same letters typed in another way pass', async () => {
  assert.equal(await check('cafe\u0301 \u0438\u0306', await make('caf\u00e9 \u0439', QUICK)), true);
});

test('passwords.G2 the stored text is never the same twice', async () => {
  assert.notEqual(await make('secret', QUICK), await make('secret', QUICK));
});

test('passwords.G2 the stored text does not show the password', async () => {
  const stored = await make('secret', QUICK);
  assert.match(stored, /^scrypt\$4\$[0-9a-f]{32}\$[0-9a-f]{64}$/);
  assert.equal(stored.includes('secret'), false);
});

test('passwords.G3 a damaged text lets nobody in', async () => {
  const good = await make('secret', QUICK);
  const [scheme, cost, salt, hash] = good.split('$');
  for (const bad of ['', undefined, 'secret', good.slice(0, -1), `${good}0`, `${scheme}$0$${salt}$${hash}`, `${scheme}$60$${salt}$${hash}`,
    `md5$${cost}$${salt}$${hash}`, `${scheme}$${cost}$${salt}$`, `${scheme}$${cost}$${hash.slice(0, 32)}$${hash}`]) {
    assert.equal(await check('secret', bad), false);
  }
});

test('passwords.G4 a text made with less work is told', async () => {
  const stored = await make('secret', QUICK);
  assert.equal(outdated(stored), true);
  assert.equal(outdated(stored, QUICK + 1), true);
  assert.equal(outdated(stored, QUICK), false);
  assert.equal(outdated('plain text'), true);
});
