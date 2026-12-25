// Three jobs; the letter always fails, and the worker with the picture falls silent once.
import { JobQueue } from '../job_queue.js';

let now = 0;
const queue = new JobQueue(2, 10, () => now);
queue.add('shrink a picture');
queue.add('send a letter');
queue.add('put out a fire', 5);
let silent = true;
while (queue.size() > 0) {
  const taken = queue.take();
  if (taken === undefined) {
    now += 10;
    console.log('  ... nobody answered for 10 s');
  } else if (taken.job.includes('picture') && silent) {
    silent = false;
    console.log(`${taken.job}, attempt ${taken.attempt}: the worker is silent`);
  } else if (taken.job.includes('letter')) {
    console.log(`${taken.job}, attempt ${taken.attempt}: failed`);
    queue.failed(taken);
  } else {
    console.log(`${taken.job}, attempt ${taken.attempt}: done`);
    queue.done(taken);
  }
}
console.log('given up:', queue.dead());
