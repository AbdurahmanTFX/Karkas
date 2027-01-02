// Signs in with the blocks passwords, sessions and rate_limiter beside it.
import { check, make } from '../../passwords/passwords.js';
import { RateLimiter } from '../../rate_limiter/rate_limiter.js';
import { Sessions } from '../../sessions/sessions.js';
import { Login } from '../login.js';

const COST = 14; // leave it out in a program: here nobody shall wait
const accounts = new Map([['ann', { user: 'user 1', stored: await make('tea', COST) }]]);
const sessions = new Sessions(1800, 86400);
const attempts = new RateLimiter(1 / 30, 3);

const door = new Login({
  findAccount: (name) => accounts.get(name),
  check,
  openSession: (user) => sessions.open(user),
  wait: (name) => attempts.take(name),
  nobody: await make('a password nobody knows', COST),
});
const users = [];
for (const [name, password] of [[' Ann ', 'tea'], ['ann', 'coffee'], ['bob', 'tea'], ['ann', 'milk'], ['ann', 'tea']]) {
  const { token, wait } = await door.signIn(name, password);
  const user = token ? sessions.find(token) : undefined;
  users.push(user);
  console.log(`'${name}' '${password}':`, user ?? (wait > 0 ? `wait ${wait.toFixed()} s` : 'name or password is wrong'));
}
if (users.map(String).join() !== 'user 1,undefined,undefined,undefined,undefined') throw new Error('these blocks do not fit together');
