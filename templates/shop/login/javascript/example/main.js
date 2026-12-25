// Simple stand-ins for the blocks passwords, sessions and rate_limiter.
import { Login } from '../login.js';

const accounts = new Map([['ann', { user: 'user 1', stored: 'stored:tea' }]]);
const attempts = new Map();
const door = new Login({
  findAccount: (name) => accounts.get(name),
  check: async (password, stored) => stored === `stored:${password}`,
  openSession: (user) => `token of ${user}`,
  wait: (name) => {
    attempts.set(name, (attempts.get(name) ?? 0) + 1);
    return attempts.get(name) <= 3 ? 0 : 30;
  },
  nobody: 'stored:?',
});
for (const [name, password] of [[' Ann ', 'tea'], ['ann', 'coffee'], ['bob', 'tea'], ['ann', 'milk'], ['ann', 'tea']]) {
  const { token, wait } = await door.signIn(name, password);
  console.log(`'${name}' '${password}':`, token ?? (wait > 0 ? `wait ${wait} s` : 'name or password is wrong'));
}
