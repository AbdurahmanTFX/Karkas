// Notes of version 0 are brought to version 2; notes of version 9 are refused.
import { Migrations } from '../migrations.js';

const steps = new Migrations([
  (notes) => ({ notes }), // 1: a list becomes an object
  (data) => ({ ...data, language: 'en' }), // 2: it knows its language
]);
console.log('today:', steps.today());
const data = await steps.run(0, ['bread', 'tea'], (version, now) => console.log(`  saved as version ${version}: ${JSON.stringify(now)}`));
console.log('the program works with', JSON.stringify(data));
const same = await steps.run(2, data, console.log);
console.log('of today, nothing to do:', JSON.stringify(same) === JSON.stringify(data));
await steps.run(9, data, console.log).catch(() => console.log('version 9 is refused'));
