// A game with two bullets at a time.
import { ObjectPool } from '../object_pool.js';

const pool = new ObjectPool(2, () => ({ x: 0 }), (bullet) => { bullet.x = 0; });
const first = pool.take();
pool.take();
first.x = 90;
console.log('a third one:', pool.take());
console.log('the first hit the wall and is given back:', pool.give(first), ' twice:', pool.give(first));
const again = pool.take();
console.log('the next shot is the same object:', again === first, ' as new:', again);
console.log('made so far:', pool.size());
