// A service for notes without a network: seventeen requests go through all of it, from the address they come from to the note.
// The blocks of the kit at work together: settings, logger, rate_limiter, router, sessions, login, passwords, permissions, validator and
// idempotency. The example has its own clock.
import { Conflict, Idempotency } from '../../idempotency/idempotency.js';
import { Logger } from '../../logger/logger.js';
import { Login } from '../../login/login.js';
import { check, make } from '../../passwords/passwords.js';
import { Permissions } from '../../permissions/permissions.js';
import { RateLimiter } from '../../rate_limiter/rate_limiter.js';
import { Router } from '../../router/router.js';
import { Sessions } from '../../sessions/sessions.js';
import { Settings } from '../../settings/settings.js';
import { Validator } from '../../validator/validator.js';

const COST = 14; // leave it out in a program: here nobody shall wait
let now = 0;
const clock = () => now;

const options = new Settings({ burst: 60, session: 1800 });
options.load('{"burst": 3}'); // from the file of this server
const written = []; // the lines of the log
const log = new Logger((text) => {
  written.push(text);
  console.log(text);
}, { now: () => `${now} s` });
const limits = new RateLimiter(1, options.get('burst'), clock);
const attempts = new RateLimiter(1 / 30, 3, clock);
const sessions = new Sessions(options.get('session'), 86400, clock);
const accounts = new Map([['ann', { user: 'ann', stored: await make('tea', COST) }], ['bob', { user: 'bob', stored: await make('milk', COST) }]]);
const door = new Login({
  findAccount: (name) => accounts.get(name),
  check,
  openSession: (user) => sessions.open(user),
  wait: (name) => attempts.take(name),
  nobody: await make('a password nobody knows', COST),
});
const rights = new Permissions();
rights.grant('reader', 'notes.read');
rights.grant('writer', 'notes.add');
rights.include('writer', 'reader');
rights.include('ann', 'writer');
rights.include('bob', 'reader');
const form = new Validator({ text: { kind: 'text', least: 1, most: 100 } });
const once = new Idempotency(3600, clock);
const notes = new Map();

async function signIn({ body }) {
  const { token, wait } = await door.signIn(body.name, body.password);
  if (token) return [200, token];
  return wait > 0 ? [429, wait] : [401, 'name or password is wrong'];
}

async function addNote({ user, body, key }) {
  if (!rights.can(user, 'notes.add')) return [403, 'not yours'];
  const problems = form.check(body);
  if (problems.length > 0) return [422, problems.map((p) => `${p.field}: ${p.code}`)];
  try {
    return [201, await once.run(`${user} ${key}`, JSON.stringify(body), () => {
      const id = String(notes.size + 1);
      notes.set(id, body.text);
      return id;
    })];
  } catch (error) {
    if (error instanceof Conflict) return [409, 'this key came with another note'];
    throw error;
  }
}

function readNote({ user, params }) {
  if (!rights.can(user, 'notes.read')) return [403, 'not yours'];
  return notes.has(params.id) ? [200, notes.get(params.id)] : [404, 'no such note'];
}

const routes = new Router();
routes.add('POST', '/login', { handler: signIn, signedIn: false });
routes.add('POST', '/notes', { handler: addNote, signedIn: true });
routes.add('GET', '/notes/{id}', { handler: readNote, signedIn: true });

async function answer(address, method, path, { token = '', body = {}, key = '' } = {}) {
  const wait = limits.take(address);
  if (wait > 0) return [429, wait];
  const { route, params, allowed } = routes.find(method, path);
  if (!route) return allowed.length > 0 ? [405, allowed] : [404, 'no such page'];
  const user = sessions.find(token);
  if (route.signedIn && user === undefined) return [401, 'sign in first'];
  const [status, said] = await route.handler({ user, params, body, key });
  log.log('info', `${method} ${path}`, { status, user: user ?? '', token });
  return [status, said];
}

const seen = [];
async function ask(...request) {
  now += 1;
  const [status, said] = await answer('10.0.0.1', ...request);
  seen.push(status);
  return said;
}

await ask('GET', '/notes/1');
await ask('POST', '/login', { body: { name: 'ann', password: 'coffee' } });
const ann = await ask('POST', '/login', { body: { name: 'Ann', password: 'tea' } });
const bob = await ask('POST', '/login', { body: { name: 'bob', password: 'milk' } });
await ask('POST', '/notes', { token: ann, body: { text: '' }, key: 'a' });
const first = await ask('POST', '/notes', { token: ann, body: { text: 'Buy bread' }, key: 'b' });
const second = await ask('POST', '/notes', { token: ann, body: { text: 'Buy bread' }, key: 'b' }); // the answer got lost, the browser asks again
await ask('POST', '/notes', { token: ann, body: { text: 'Buy milk' }, key: 'b' });
await ask('POST', '/notes', { token: bob, body: { text: 'Mine' }, key: 'c' });
const text = await ask('GET', '/notes/1', { token: bob });
await ask('DELETE', '/login');
await ask('GET', '/nothing');
for (const password of ['one', 'two', 'three', 'four']) await ask('POST', '/login', { body: { name: 'bob', password } }); // three tries at once, the right one was the first
now += 1800;
await ask('GET', '/notes/1', { token: bob }); // half an hour without a word: Bob is signed out
console.log('answers:', ...seen);
const crowd = [];
for (let n = 0; n < 5; n += 1) crowd.push((await answer('10.0.0.2', 'GET', '/notes/1'))[0]); // all at once
console.log('a crowd:', ...crowd);
const right = seen.join() === '401,401,200,200,422,201,201,409,403,200,405,404,401,401,429,429,401' && crowd.join() === '401,401,401,429,429'
  && first === '1' && second === '1' && text === 'Buy bread' && notes.size === 1 && log.last().join() === written.join() && written.length === 13 && !written.join().includes(ann);
if (!right) throw new Error('these blocks do not fit together');
