// A payment comes twice, then its key comes with another sum.
import { Conflict, Idempotency } from '../idempotency.js';

let now = 0;
const once = new Idempotency(3600, () => now);
const receipts = [];

async function pay(key, sum) {
  try {
    return await once.run(key, `pay ${sum}`, async () => `receipt ${receipts.push(sum)} for ${sum}`);
  } catch (error) {
    if (error instanceof Conflict) return 'refused: this key was another payment';
    throw error;
  }
}

console.log(await pay('k1', 5));
console.log(await pay('k1', 5), '(again)');
console.log(await pay('k1', 500));
console.log(await pay('k2', 7));
console.log('paid', receipts.length, 'times, answers kept:', once.size());
now = 3600;
console.log('an hour later answers kept:', once.size());
