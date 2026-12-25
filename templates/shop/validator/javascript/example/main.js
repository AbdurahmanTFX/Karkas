// A form that is right and one with five things wrong.
import { Validator } from '../validator.js';

const form = new Validator({
  name: { kind: 'text', least: 1, most: 20 },
  age: { kind: 'whole', least: 0, most: 150 },
  mail: { kind: 'text', test: (mail) => mail.includes('@') },
  news: { kind: 'yesNo', required: false },
});
console.log('right:', form.check({ name: 'Ann', age: 30, mail: 'ann@example.org' }));
for (const { field, code } of form.check({ name: '', age: 200, mail: 'nowhere', news: 'maybe', admin: true })) console.log(`  ${field}: ${code}`);
