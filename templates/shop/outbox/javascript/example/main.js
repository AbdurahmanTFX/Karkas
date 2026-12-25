// The network breaks after the first message; after a restart the rest goes.
import { Outbox } from '../outbox.js';

let disk = [];
const store = (messages) => { disk = structuredClone(messages); }; // a program writes a file here
const brokenAfter = (count) => {
  let left = count;
  return async (number, text) => {
    left -= 1;
    console.log(`  ${number} ${text}: ${left >= 0 ? 'taken' : 'no network'}`);
    return left >= 0;
  };
};

let box = new Outbox(store);
for (const text of ['hello', 'are you there?', 'bye']) box.add(text);
console.log('sent:', await box.send(brokenAfter(1)), ' waiting:', box.waiting());
console.log('the program starts again');
box = new Outbox(store, disk);
console.log('sent:', await box.send(brokenAfter(99)), ' waiting:', box.waiting());
