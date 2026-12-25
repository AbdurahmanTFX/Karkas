// Two requests a second, three at once after a rest. Ann floods, Bob does not notice.
import { RateLimiter } from '../rate_limiter.js';

let now = 0;
const limiter = new RateLimiter(2, 3, () => now);
for (const [at, key] of [[0, 'ann'], [0, 'ann'], [0, 'ann'], [0, 'ann'], [0, 'bob'], [0.25, 'ann'], [0.5, 'ann']]) {
  now = at;
  const wait = limiter.take(key);
  console.log(`${String(at).padStart(4)} s  ${key}  ${wait === 0 ? 'passes' : `waits ${wait.toFixed(2)} s`}`);
}
console.log('keys known:', limiter.size());
