import test from 'node:test';
import assert from 'node:assert/strict';
import { Login } from '../../login.js';

function bench() {
  const b = { wait: 0, checked: [], opened: [] };
  b.door = new Login({
    findAccount: async (name) => (name === 'ann' ? { user: 'user 1', stored: 'stored:pw' } : undefined),
    check: async (password, stored) => {
      b.checked.push(stored);
      return stored === `stored:${password}`;
    },
    openSession: (user) => {
      b.opened.push(user);
      return `token of ${user}`;
    },
    wait: (name) => (name === 'ann' ? b.wait : 0),
    nobody: 'stored:nobody',
  });
  return b;
}

test('login.G1 the right name and password open a session', async () => {
  const { door, opened } = bench();
  assert.deepEqual(await door.signIn('ann', 'pw'), { token: 'token of user 1', wait: 0 });
  assert.deepEqual(opened, ['user 1']);
});

test('login.G1 a wrong password opens none', async () => {
  const { door, opened } = bench();
  assert.deepEqual(await door.signIn('ann', 'wrong'), { token: undefined, wait: 0 });
  assert.equal((await door.signIn('ann', '')).token, undefined);
  assert.deepEqual(opened, []);
});

test('login.G1 a name is taken without regard to case and spaces around it', async () => {
  const { door } = bench();
  assert.ok((await door.signIn(' Ann\n', 'pw')).token);
  assert.ok((await door.signIn('ANN', 'pw')).token);
  assert.equal((await door.signIn('an n', 'pw')).token, undefined);
  assert.equal((await door.signIn('  ', 'pw')).token, undefined);
});

test('login.G2 an unknown name looks like a wrong password', async () => {
  const { door, checked, opened } = bench();
  assert.deepEqual(await door.signIn('ann', 'x'), await door.signIn('zoe', 'x'));
  assert.deepEqual(checked, ['stored:pw', 'stored:nobody']); // the same work
  assert.equal((await door.signIn('zoe', 'nobody')).token, undefined); // not even with the password of nobody
  assert.deepEqual(opened, []);
});

test('login.G3 too many attempts have to wait, the right password too', async () => {
  const b = bench();
  b.wait = 7.5;
  assert.deepEqual(await b.door.signIn('Ann', 'pw'), { token: undefined, wait: 7.5 });
  b.wait = 0;
  assert.ok((await b.door.signIn('ann', 'pw')).token);
});

test('login.G3 an attempt that has to wait does no work', async () => {
  const b = bench();
  b.wait = 0.5;
  await b.door.signIn('ann', 'pw');
  assert.deepEqual([b.checked, b.opened], [[], []]);
});
