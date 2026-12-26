// Little work here, so that the example is quick; leave the second argument out in a program.
import { check, make, outdated } from '../passwords.js';

const stored = await make('correct horse', 12);
console.log('stored as:', `${stored.slice(0, 10)}...`);
console.log('the right one:', await check('correct horse', stored), ' a wrong one:', await check('Correct horse', stored));
console.log('the same password again gives another text:', (await make('correct horse', 12)) !== stored);
console.log('made with less work than today:', outdated(stored));
console.log('a damaged text lets nobody in:', await check('correct horse', stored.slice(0, -4)));
